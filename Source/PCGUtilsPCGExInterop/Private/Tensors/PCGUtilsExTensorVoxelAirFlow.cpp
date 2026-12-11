// Copyright Max Harris

#include "Tensors/PCGUtilsExTensorVoxelAirFlow.h"

#include "Containers/PCGExManagedObjects.h"
#include "Core/PCGExContext.h"
#include "Data/PCGBasePointData.h"
#include "PCGContext.h"
#include "PCGExCoreMacros.h"
#include "Utils/PCGLogErrors.h"
#include "Voxel/PCGVoxelPointIO.h"

#define LOCTEXT_NAMESPACE "PCGUtilsExTensorVoxelAirFlow"

namespace PCGUtilsExTensorVoxelAirFlowPrivate
{
	const FText& AirFlowTensorTitle()
	{
		static const FText Title = LOCTEXT("ErrorTitle", "Tensor : Voxel Air Flow");
		return Title;
	}

	void AirFlowTensorError(FPCGContext* Context, const FText& Message, int32 InputIndex = INDEX_NONE)
	{
		PCGLog::LogErrorOnGraph(PCGVoxel::FormatError(AirFlowTensorTitle(), InputIndex, Message), Context);
	}
}

FPCGUtilsExTensorVoxelAirFlowConfig::FPCGUtilsExTensorVoxelAirFlowConfig()
	: FPCGExTensorConfigBase(false, true)
	, Wind(FVector(500.0, 0.0, 0.0))
{
	Wind.Attribute.Update(TEXT("@Data.Wind"));
}

namespace PCGUtilsExTensorVoxelAirFlow
{
	PCGExTensor::FTensorSample SampleSnapshot(const FPCGUtilsExVoxelAirFlowSnapshot& InSnapshot, const FPCGUtilsExTensorVoxelAirFlowConfig& InConfig, const FTransform& InProbe)
	{
		const FVector Position = InProbe.GetLocation();
		FVector Sum = FVector::ZeroVector;
		int32 Contributions = 0;
		for (const PCGUtilsExVoxelAirFlow::FFlowField& Field : InSnapshot.Fields)
		{
			FVector Flow;
			if (Field.SampleWorld(Position, InConfig.Sampling, InConfig.MaxDistance, Flow))
			{
				Sum += Flow;
				++Contributions;
			}
		}

		// Outside every set's air, or in a solid or sealed cell: Effectors stays 0, so samplers skip this tensor.
		if (Contributions == 0)
		{
			return PCGExTensor::FTensorSample();
		}

		FVector Vector = InConfig.bNormalize ? Sum.GetSafeNormal() * InConfig.NormalizedLength : Sum;
		Vector *= InConfig.PotencyValue.Constant * InConfig.PotencyScale;

		// Still air still counts as influence: a zero vector with Effectors > 0 (no NaN rotation).
		PCGExTensor::FTensorSample Sample;
		Sample.DirectionAndSize = Vector;
		Sample.Rotation = Vector.IsNearlyZero() ? FQuat::Identity : FRotationMatrix::MakeFromX(Vector.GetSafeNormal()).ToQuat();
		Sample.Effectors = Contributions;
		Sample.Weight = InConfig.TensorWeight;
		return InConfig.Mutations.Mutate(InProbe, Sample);
	}
}

PCGExTensor::FTensorSample FPCGUtilsExTensorVoxelAirFlowOperation::Sample(const int32 InSeedIndex, const FTransform& InProbe) const
{
	if (!Snapshot.IsValid())
	{
		return PCGExTensor::FTensorSample();
	}
	return PCGUtilsExTensorVoxelAirFlow::SampleSnapshot(*Snapshot, Config, InProbe);
}

TSharedPtr<PCGExTensorOperation> UPCGUtilsExTensorVoxelAirFlowFactory::CreateOperation(FPCGExContext* InContext) const
{
	TSharedPtr<FPCGUtilsExTensorVoxelAirFlowOperation> NewOperation = MakeShared<FPCGUtilsExTensorVoxelAirFlowOperation>();
	NewOperation->Factory = this;
	NewOperation->Config = Config;
	NewOperation->Snapshot = Snapshot;
	NewOperation->BaseConfig = NewOperation->Config;
	if (!NewOperation->Init(InContext, this))
	{
		return nullptr;
	}
	return NewOperation;
}

PCGExFactories::EPreparationResult UPCGUtilsExTensorVoxelAirFlowFactory::InitInternalData(FPCGExContext* InContext)
{
	using namespace PCGUtilsExTensorVoxelAirFlowPrivate;
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGUtilsExTensorVoxelAirFlowFactory::InitInternalData);

	const PCGExFactories::EPreparationResult Result = Super::InitInternalData(InContext);
	if (Result != PCGExFactories::EPreparationResult::Success)
	{
		return Result;
	}
	check(InContext);
	const FText& Title = AirFlowTensorTitle();

	// ---- Sources, read once in world space ----
	TArray<PCGUtilsExVoxelAirFlow::FSource> Sources;
	const TArray<FPCGTaggedData> SourceInputs = InContext->InputData.GetInputsByPin(PCGUtilsExTensorVoxelAirFlow::SourcesPinLabel);
	for (int32 SourceIndex = 0; SourceIndex < SourceInputs.Num(); ++SourceIndex)
	{
		const UPCGBasePointData* SourcePoints = Cast<const UPCGBasePointData>(SourceInputs[SourceIndex].Data);
		if (!SourcePoints || SourcePoints->GetNumPoints() == 0)
		{
			continue;
		}
		const FText Where = FText::Format(LOCTEXT("SourceWhere", "Sources input {0}"), FText::AsNumber(SourceIndex));
		auto FailSource = [&](const FText& Message)
		{
			AirFlowTensorError(InContext, FText::Format(LOCTEXT("SourceFail", "{0}: {1}"), Where, Message));
		};
		const bool bForce = PCGVoxelPointIO::HasPointAttribute(SourcePoints, Config.ForceAttribute);
		const bool bOutflow = PCGVoxelPointIO::HasPointAttribute(SourcePoints, Config.OutflowAttribute);
		const bool bSwirl = PCGVoxelPointIO::HasPointAttribute(SourcePoints, Config.SwirlAttribute);
		if (!bForce && !bOutflow && !bSwirl)
		{
			// One invariant: a source needs at least one effect attribute. The message names all three names searched.
			FailSource(FText::Format(LOCTEXT("NoSourceAttribute",
				"none of Force Attribute '{0}', Outflow Attribute '{1}' and Swirl Attribute '{2}' exists on its points; a source needs at least one."),
				FText::FromName(Config.ForceAttribute), FText::FromName(Config.OutflowAttribute), FText::FromName(Config.SwirlAttribute)));
			return PCGExFactories::EPreparationResult::Fail;
		}
		auto Selector = [](FName Name)
		{
			FPCGAttributePropertyInputSelector Out;
			Out.SetAttributeName(Name);
			return Out;
		};
		const int32 NumSourcePoints = SourcePoints->GetNumPoints();
		TArray<FVector> Forces;
		TArray<double> Outflows, Swirls, Radii;
		if (bForce && !PCGVoxelPointIO::ReadPointValues<FVector>(InContext, SourcePoints, Selector(Config.ForceAttribute), Forces, Title, INDEX_NONE,
				LOCTEXT("ForceLabel", "Force Attribute"), LOCTEXT("ForceType", "a Vector")))
		{
			return PCGExFactories::EPreparationResult::Fail;
		}
		if (bOutflow && !PCGVoxelPointIO::ReadPointValues<double>(InContext, SourcePoints, Selector(Config.OutflowAttribute), Outflows, Title, INDEX_NONE,
				LOCTEXT("OutflowLabel", "Outflow Attribute"), LOCTEXT("OutflowType", "a number")))
		{
			return PCGExFactories::EPreparationResult::Fail;
		}
		if (bSwirl && !PCGVoxelPointIO::ReadPointValues<double>(InContext, SourcePoints, Selector(Config.SwirlAttribute), Swirls, Title, INDEX_NONE,
				LOCTEXT("SwirlLabel", "Swirl Attribute"), LOCTEXT("SwirlType", "a number")))
		{
			return PCGExFactories::EPreparationResult::Fail;
		}
		if (!Config.bRadiusFromBounds && !PCGVoxelPointIO::ReadPointValues<double>(InContext, SourcePoints, Selector(Config.RadiusAttribute), Radii, Title, INDEX_NONE,
				LOCTEXT("RadiusLabel", "Radius Attribute"), LOCTEXT("RadiusType", "a number")))
		{
			return PCGExFactories::EPreparationResult::Fail;
		}
		const TConstPCGValueRange<FTransform> SourceTransforms = SourcePoints->GetConstTransformValueRange();
		const TConstPCGValueRange<FVector> BoundsMin = SourcePoints->GetConstBoundsMinValueRange();
		const TConstPCGValueRange<FVector> BoundsMax = SourcePoints->GetConstBoundsMaxValueRange();
		for (int32 Point = 0; Point < NumSourcePoints; ++Point)
		{
			const FTransform& Transform = SourceTransforms[Point];
			PCGUtilsExVoxelAirFlow::FSource Source;
			Source.Position = Transform.GetLocation();
			Source.Axis = Transform.GetRotation().GetUpVector();
			if (bForce)
			{
				Source.Force = (Config.ForceSpace == EPCGUtilsExAirFlowSourceSpace::Point ? Transform.GetRotation().RotateVector(Forces[Point]) : Forces[Point])
					* Config.SourceStrength;
			}
			Source.Outflow = bOutflow ? Outflows[Point] * Config.SourceStrength : 0.0;
			Source.Swirl = bSwirl ? Swirls[Point] * Config.SourceStrength : 0.0;
			if (Config.bRadiusFromBounds)
			{
				Source.Radius = ((BoundsMax[Point] - BoundsMin[Point]) * 0.5 * Transform.GetScale3D().GetAbs()).GetMax();
				if (!(Source.Radius > 0.0))
				{
					FailSource(FText::Format(LOCTEXT("ZeroBoundsRadius",
						"point {0}: its largest scaled half-size is {1}, so it reaches nowhere; it must be greater than 0. Give the point bounds, or turn Radius From Bounds off and set Radius Attribute."),
						FText::AsNumber(Point), FText::AsNumber(Source.Radius)));
					return PCGExFactories::EPreparationResult::Fail;
				}
			}
			else
			{
				Source.Radius = Radii[Point];
				if (!(Source.Radius > 0.0))
				{
					FailSource(FText::Format(LOCTEXT("BadRadius", "point {0}: Radius Attribute '{1}' is {2}; it must be greater than 0."),
						FText::AsNumber(Point), FText::FromName(Config.RadiusAttribute), FText::AsNumber(Source.Radius)));
					return PCGExFactories::EPreparationResult::Fail;
				}
			}
			if (!Source.Force.IsNearlyZero() || Source.Outflow != 0.0 || Source.Swirl != 0.0)
			{
				Sources.Add(Source);
			}
		}
	}
	const bool bHasSourceData = !SourceInputs.IsEmpty();

	// ---- One solve per voxel set ----
	TSharedPtr<FPCGUtilsExVoxelAirFlowSnapshot> NewSnapshot = MakeShared<FPCGUtilsExVoxelAirFlowSnapshot>();
	const TArray<FPCGTaggedData> Inputs = InContext->InputData.GetInputsByPin(PCGUtilsExTensorVoxelAirFlow::VoxelsPinLabel);
	if (Inputs.IsEmpty())
	{
		AirFlowTensorError(InContext, LOCTEXT("NoVoxels", "the Voxels pin has no data; it needs at least one voxel set (point data) for the wind to blow past."));
		return PCGExFactories::EPreparationResult::Fail;
	}

	PCGUtilsExVoxelAirFlow::FSolveParams Params;
	Params.WindSpace = Config.WindSpace;
	Params.WakeLength = Config.WakeLength;
	Params.WakeStrength = Config.WakeStrength;
	Params.TurbulenceStrength = Config.TurbulenceStrength;
	Params.TurbulenceSize = Config.TurbulenceSize;
	Params.SourceFalloff = Config.SourceFalloff;
	Params.AirCellVoxels = Config.AirCellVoxels;
	Params.SolidFraction = Config.SolidFraction;
	Params.Padding = Config.Padding;
	Params.bGroundAtBottom = Config.bGroundAtBottom;
	Params.MaxAirCells = Config.MaxAirCells;
	Params.SmoothPasses = Config.SmoothPasses;
	Params.MaxIterations = Config.MaxIterations;
	Params.Tolerance = Config.Tolerance;
	Params.bComputeDistance = Config.MaxDistance > 0;
	Params.Seed = Seed;

	for (int32 InputIndex = 0; InputIndex < Inputs.Num(); ++InputIndex)
	{
		const UPCGBasePointData* Points = Cast<const UPCGBasePointData>(Inputs[InputIndex].Data);
		if (!Points)
		{
			AirFlowTensorError(InContext, FText::Format(LOCTEXT("NotPoints", "the data is a {0}; the Voxels pin takes voxel sets, which are point data."),
				FText::FromString(Inputs[InputIndex].Data ? Inputs[InputIndex].Data->GetClass()->GetName() : TEXT("null"))), InputIndex);
			return PCGExFactories::EPreparationResult::Fail;
		}
		FPCGVoxelGrid Grid;
		if (!FPCGVoxelGrid::Build(InContext, Points, Config.Grid, Title, InputIndex, Grid))
		{
			return PCGExFactories::EPreparationResult::Fail; // Build logged the exact failed invariant.
		}
		if (Grid.NumCells() == 0)
		{
			continue; // An empty set has no solids to blow past: no air for it.
		}

		FText Error;
		if (!Config.Wind.TryReadDataValue(Points, Params.Wind, Error, LOCTEXT("WindLabel", "Wind"), InputIndex))
		{
			AirFlowTensorError(InContext, Error);
			return PCGExFactories::EPreparationResult::Fail;
		}
		Params.InputIndex = InputIndex;

		PCGUtilsExVoxelAirFlow::FFlowField& Field = NewSnapshot->Fields.AddDefaulted_GetRef();
		if (!PCGUtilsExVoxelAirFlow::Solve(Grid, Sources, bHasSourceData, Params, Field, Error))
		{
			AirFlowTensorError(InContext, Error, InputIndex);
			return PCGExFactories::EPreparationResult::Fail;
		}
		if (!Field.bConverged)
		{
			PCGLog::LogWarningOnGraph(PCGVoxel::FormatError(Title, InputIndex, FText::Format(
				LOCTEXT("NotConverged", "the solve stopped at Max Iterations ({0}) with its error at {1} of the start, above Tolerance ({2}); some air may still push into walls. Raise Max Iterations or Air Cell Voxels."),
				FText::AsNumber(Config.MaxIterations), FText::AsNumber(Field.ErrorRatio), FText::AsNumber(Config.Tolerance))), InContext);
		}
	}

	if (NewSnapshot->Fields.IsEmpty())
	{
		PCGLog::LogWarningOnGraph(PCGVoxel::FormatError(Title, INDEX_NONE,
			LOCTEXT("AllEmpty", "every voxel set on the Voxels pin is empty, so there is no air to sample. The tensor gives no samples.")), InContext);
	}

	Snapshot = NewSnapshot;
	return PCGExFactories::EPreparationResult::Success;
}

UPCGUtilsExCreateTensorVoxelAirFlowSettings::UPCGUtilsExCreateTensorVoxelAirFlowSettings()
	: Wind(FVector(500.0, 0.0, 0.0))
{
	// Update parses the @Data. prefix into the domain; the constructor's default name would keep it in the name.
	Wind.Attribute.Update(TEXT("@Data.Wind"));
}

#if WITH_EDITOR
TArray<FPCGSettingsOverridableParam> UPCGUtilsExCreateTensorVoxelAirFlowSettings::GatherOverridableParams() const
{
	TArray<FPCGSettingsOverridableParam> Params = Super::GatherOverridableParams();
	PCGUtilsInputShorthands::ApplyOverrideLabels(Params);
	return Params;
}
#endif

FPCGUtilsExTensorVoxelAirFlowConfig UPCGUtilsExCreateTensorVoxelAirFlowSettings::MakeConfig() const
{
	FPCGUtilsExTensorVoxelAirFlowConfig Config;
	Config.TensorWeight = TensorWeight;
	Config.PotencyValue.Input = EPCGExInputValueType::Constant;
	Config.PotencyValue.Constant = Potency;
	Config.WeightValue.Input = EPCGExInputValueType::Constant;
	Config.WeightValue.Constant = 1.0;
	Config.Mutations = Mutations;
	Config.Sampling = Sampling;
	Config.MaxDistance = MaxDistance;
	Config.bNormalize = bNormalize;
	Config.NormalizedLength = NormalizedLength;
	Config.Grid = Grid;
	Config.Wind = Wind;
	Config.WindSpace = WindSpace;
	Config.WakeLength = WakeLength;
	Config.WakeStrength = WakeStrength;
	Config.TurbulenceStrength = TurbulenceStrength;
	Config.TurbulenceSize = TurbulenceSize;
	Config.ForceAttribute = ForceAttribute;
	Config.ForceSpace = ForceSpace;
	Config.OutflowAttribute = OutflowAttribute;
	Config.SwirlAttribute = SwirlAttribute;
	Config.bRadiusFromBounds = bRadiusFromBounds;
	Config.RadiusAttribute = RadiusAttribute;
	Config.SourceFalloff = SourceFalloff;
	Config.SourceStrength = SourceStrength;
	Config.AirCellVoxels = AirCellVoxels;
	Config.SolidFraction = SolidFraction;
	Config.Padding = Padding;
	Config.bGroundAtBottom = bGroundAtBottom;
	Config.MaxAirCells = MaxAirCells;
	Config.SmoothPasses = SmoothPasses;
	Config.MaxIterations = MaxIterations;
	Config.Tolerance = Tolerance;
	return Config;
}

bool UPCGUtilsExCreateTensorVoxelAirFlowSettings::ValidateConfig(const FPCGUtilsExTensorVoxelAirFlowConfig& C, FText& OutError)
{
	auto Bad = [&OutError](const TCHAR* Name, double Value, const FText& Expected)
	{
		OutError = FText::Format(LOCTEXT("BadSetting", "{0} is {1}; it must be {2}."), FText::FromString(Name), FText::AsNumber(Value), Expected);
		return false;
	};
	auto BadName = [&OutError](const TCHAR* Name, const FText& Why)
	{
		OutError = FText::Format(LOCTEXT("BadName", "{0} is None; {1}"), FText::FromString(Name), Why);
		return false;
	};

	if (C.AirCellVoxels < 1 || C.AirCellVoxels > 16) { return Bad(TEXT("Air Cell Voxels"), C.AirCellVoxels, LOCTEXT("R1to16", "from 1 to 16")); }
	if (!(C.SolidFraction >= 0.0 && C.SolidFraction < 1.0)) { return Bad(TEXT("Solid Fraction"), C.SolidFraction, LOCTEXT("R0to1Open", "at least 0 and below 1")); }
	if (C.Padding < 0) { return Bad(TEXT("Padding"), C.Padding, LOCTEXT("R0", "0 or greater")); }
	if (!(C.WakeLength >= 0.0)) { return Bad(TEXT("Wake Length"), C.WakeLength, LOCTEXT("R0", "0 or greater")); }
	if (!(C.WakeStrength >= 0.0 && C.WakeStrength <= 1.0)) { return Bad(TEXT("Wake Strength"), C.WakeStrength, LOCTEXT("R0to1", "from 0 to 1")); }
	if (!(C.TurbulenceStrength >= 0.0)) { return Bad(TEXT("Turbulence Strength"), C.TurbulenceStrength, LOCTEXT("R0", "0 or greater")); }
	if (C.TurbulenceStrength > 0.0 && !(C.TurbulenceSize > 0.0)) { return Bad(TEXT("Turbulence Size"), C.TurbulenceSize, LOCTEXT("RPosTurb", "greater than 0 while Turbulence Strength is above 0")); }
	if (C.SmoothPasses < 0) { return Bad(TEXT("Smooth Passes"), C.SmoothPasses, LOCTEXT("R0", "0 or greater")); }
	if (C.MaxIterations < 0) { return Bad(TEXT("Max Iterations"), C.MaxIterations, LOCTEXT("R0", "0 or greater")); }
	if (!(C.Tolerance >= 0.0)) { return Bad(TEXT("Tolerance"), C.Tolerance, LOCTEXT("R0", "0 or greater")); }
	if (C.MaxAirCells < 1) { return Bad(TEXT("Max Air Cells"), C.MaxAirCells, LOCTEXT("R1", "1 or greater")); }
	if (C.MaxDistance < 0) { return Bad(TEXT("Max Distance"), C.MaxDistance, LOCTEXT("R0", "0 or greater")); }
	if (C.bNormalize && !(C.NormalizedLength >= 0.0)) { return Bad(TEXT("Normalized Length"), C.NormalizedLength, LOCTEXT("R0Norm", "0 or greater while Normalize is on")); }
	if (C.ForceAttribute.IsNone()) { return BadName(TEXT("Force Attribute"), LOCTEXT("ForceNone", "it must name the Sources point attribute (Vector) holding each source's push.")); }
	if (C.OutflowAttribute.IsNone()) { return BadName(TEXT("Outflow Attribute"), LOCTEXT("OutflowNone", "it must name the Sources point attribute (Double) holding each source's outflow.")); }
	if (C.SwirlAttribute.IsNone()) { return BadName(TEXT("Swirl Attribute"), LOCTEXT("SwirlNone", "it must name the Sources point attribute (Double) holding each source's swirl.")); }
	if (!C.bRadiusFromBounds && C.RadiusAttribute.IsNone()) { return BadName(TEXT("Radius Attribute"), LOCTEXT("RadiusNone", "it must name the Sources point attribute (Double) holding each source's radius while Radius From Bounds is off.")); }
	return true;
}

TArray<FPCGPinProperties> UPCGUtilsExCreateTensorVoxelAirFlowSettings::InputPinProperties() const
{
	// Voxels first: it is the data this tensor is made from. Sources (optional) next, then the base's optional
	// Parent Tensor pin. Pins match by label, so the order does not break saved graphs.
	TArray<FPCGPinProperties> PinProperties;
	PCGEX_PIN_POINTS(PCGUtilsExTensorVoxelAirFlow::VoxelsPinLabel,
		"Voxel sets: the solid cells the wind blows past. Each set gets its own air; where two sets' air overlaps, their flows add up.",
		Required)
	PCGEX_PIN_POINTS(PCGUtilsExTensorVoxelAirFlow::SourcesPinLabel,
		"Optional flow sources: any points (not a voxel set) carrying Force, Outflow and/or Swirl attributes, each reaching out to its Radius. Every source acts on every voxel set it overlaps, on top of the wind.",
		Normal)
	PinProperties.Append(Super::InputPinProperties());
	return PinProperties;
}

UPCGExFactoryData* UPCGUtilsExCreateTensorVoxelAirFlowSettings::CreateFactory(FPCGExContext* InContext, UPCGExFactoryData* InFactory) const
{
	using namespace PCGUtilsExTensorVoxelAirFlowPrivate;

	UPCGUtilsExTensorVoxelAirFlowFactory* NewFactory = InContext->ManagedObjects->New<UPCGUtilsExTensorVoxelAirFlowFactory>();
	NewFactory->Config = MakeConfig();
	Super::CreateFactory(InContext, NewFactory); // Parent Tensor pin may override settings before the checks

	FText Error;
	if (!ValidateConfig(NewFactory->Config, Error))
	{
		AirFlowTensorError(InContext, Error);
		return nullptr;
	}

	NewFactory->Seed = InContext->GetSeed();
	NewFactory->Config.Init(InContext);
	NewFactory->BaseConfig = NewFactory->Config;
	return NewFactory; // The provider element calls Prepare next, which solves the air (InitInternalData).
}

#undef LOCTEXT_NAMESPACE
