// Copyright Max Harris

#include "Painters/PCGPainterExNoise.h"

#include "Conversions/PCGUtilsConversionRegistry.h"
#include "Core/PCGExNoise3DCommon.h"
#include "Core/PCGExNoise3DFactoryProvider.h"
#include "Core/PCGExNoise3DOperation.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Factories/PCGUtilsDynMeshVertexValueFactory.h"
#include "Helpers/PCGExNoiseGenerator.h"
#include "PCGCommon.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Serialization/ArchiveCrc32.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGPainterExNoise"

namespace PCGPainterExNoisePrivate
{
	FText PainterExNoiseTitle()
	{
		return LOCTEXT("Title", "PainterEx | Noise");
	}

	EPCGUtilsDynMeshPainterColorChannel ToPainterChannels(const FGeometryScriptColorFlags& Flags)
	{
		EPCGUtilsDynMeshPainterColorChannel Channels = EPCGUtilsDynMeshPainterColorChannel::None;
		if (Flags.bRed) Channels |= EPCGUtilsDynMeshPainterColorChannel::Red;
		if (Flags.bGreen) Channels |= EPCGUtilsDynMeshPainterColorChannel::Green;
		if (Flags.bBlue) Channels |= EPCGUtilsDynMeshPainterColorChannel::Blue;
		if (Flags.bAlpha) Channels |= EPCGUtilsDynMeshPainterColorChannel::Alpha;
		return Channels;
	}

	/**
	 * The PCGEx noise generator, initialized from stored factories rather than from a PCGEx context's pins.
	 *
	 * A Painter is evaluated inside whichever node consumes it, long after its own node ran, so there is no PCGEx
	 * context holding the Noises pin. This mirrors FNoiseGenerator::Init exactly (same order, same weights, same
	 * precomputed blend factors); the factories arrive already in Uber Noise's order. Noise3D factories do not read
	 * the context they create operations with.
	 */
	class FFactoryNoiseGenerator final : public PCGExNoise3D::FNoiseGenerator
	{
	public:
		bool InitFromFactories(TConstArrayView<TObjectPtr<const UPCGExNoise3DFactoryData>> Factories)
		{
			Operations.Reset();
			OperationsPtr.Reset();
			BlendModes.Reset();
			BlendFactors.Reset();
			TotalWeight = 0.0;

			for (const TObjectPtr<const UPCGExNoise3DFactoryData>& Factory : Factories)
			{
				const TSharedPtr<FPCGExNoise3DOperation> Operation = Factory ? Factory->CreateOperation(nullptr) : nullptr;
				if (!Operation)
				{
					continue;
				}

				const double Weight = FMath::Max(SMALL_NUMBER, Factory->ConfigBase.WeightFactor);
				TotalWeight += Weight;

				Operations.Add(Operation);
				OperationsPtr.Add(Operation.Get());
				BlendModes.Add(Operation->BlendMode);
				BlendFactors.Add(Weight / TotalWeight);
			}
			return Operations.Num() > 0;
		}
	};

	class FNoisePainterOperation final : public FPCGUtilsDynMeshPainterOperation
	{
	public:
		explicit FNoisePainterOperation(const UPCGPainterExNoiseFactoryData* InFactory)
			: Factory(InFactory)
		{
		}

		virtual bool Initialize(const FPCGUtilsDynMeshPainterEvaluationContext& InPainterContext) override
		{
			if (!FPCGUtilsDynMeshPainterOperation::Initialize(InPainterContext) || !Factory)
			{
				return false;
			}
			if (Factory->ValueType == EPCGUtilsDynMeshPainterValueType::Color
				&& ToPainterChannels(Factory->ColorChannels) == EPCGUtilsDynMeshPainterColorChannel::None)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoChannels",
					"{0}: Value Type is Color but Color Channels has no channel enabled; enable at least one of R, G, B or A."),
					PainterExNoiseTitle()), Context);
				return false;
			}

			Generator = MakeShared<FFactoryNoiseGenerator>();
			if (!Generator->InitFromFactories(Factory->Noises))
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoNoise",
					"{0}: none of the {1} connected Noise3D definitions produced a noise operation."),
					PainterExNoiseTitle(), FText::AsNumber(Factory->Noises.Num())), Context);
				return false;
			}
			Channels = ToPainterChannels(Factory->ColorChannels);
			return true;
		}

		/** Samples every vertex once, in one batch, so Evaluate is a lookup. */
		virtual bool Prepare(const FPCGUtilsDynMeshPainterEvaluationContext& InPainterContext) override
		{
			const UE::Geometry::FDynamicMesh3& Mesh = *InPainterContext.Mesh;
			TArray<int32> VertexIDs;
			TArray<FVector> Positions;
			VertexIDs.Reserve(Mesh.VertexCount());
			Positions.Reserve(Mesh.VertexCount());
			for (const int32 VertexID : Mesh.VertexIndicesItr())
			{
				VertexIDs.Add(VertexID);
				Positions.Add(ToNoiseSpace(FVector(Mesh.GetVertex(VertexID)), InPainterContext.LocalToWorld));
			}

			Values.SetNum(Mesh.MaxVertexID());
			if (Factory->ValueType == EPCGUtilsDynMeshPainterValueType::Scalar)
			{
				TArray<double> Noise;
				Noise.SetNumUninitialized(Positions.Num());
				Generator->Generate(Positions, Noise);
				for (int32 Index = 0; Index < VertexIDs.Num(); ++Index)
				{
					Values[VertexIDs[Index]] = FPCGUtilsDynMeshPainterValue::MakeScalar(static_cast<float>(Noise[Index]));
				}
			}
			else
			{
				TArray<FVector4> Noise;
				Noise.SetNumUninitialized(Positions.Num());
				Generator->Generate(Positions, Noise);
				for (int32 Index = 0; Index < VertexIDs.Num(); ++Index)
				{
					Values[VertexIDs[Index]] = FPCGUtilsDynMeshPainterValue::MakeColor(FVector4f(Noise[Index]), Channels);
				}
			}
			return true;
		}

		virtual EPCGUtilsDynMeshPainterValueType GetOutputType() const override
		{
			return Factory->ValueType;
		}

		virtual FPCGUtilsDynMeshPainterValue Evaluate(const FPCGUtilsDynMeshPainterSample& Sample) const override
		{
			if (Values.IsValidIndex(Sample.VertexID) && PainterContext && PainterContext->Mesh
				&& PainterContext->Mesh->IsVertex(Sample.VertexID))
			{
				return Values[Sample.VertexID];
			}

			// A sample that is not a prepared vertex is sampled on the spot.
			const FVector Position = Factory->Space == EPCGUtilsDynMeshSpace::World ? Sample.WorldPosition : Sample.LocalPosition;
			if (Factory->ValueType == EPCGUtilsDynMeshPainterValueType::Scalar)
			{
				return FPCGUtilsDynMeshPainterValue::MakeScalar(static_cast<float>(Generator->GetDouble(Position)));
			}
			FVector4 Color;
			Generator->Generate(MakeArrayView(&Position, 1), MakeArrayView(&Color, 1));
			return FPCGUtilsDynMeshPainterValue::MakeColor(FVector4f(Color), Channels);
		}

	private:
		FVector ToNoiseSpace(const FVector& LocalPosition, const FTransform& LocalToWorld) const
		{
			return Factory->Space == EPCGUtilsDynMeshSpace::World ? LocalToWorld.TransformPosition(LocalPosition) : LocalPosition;
		}

		TObjectPtr<const UPCGPainterExNoiseFactoryData> Factory;
		TSharedPtr<FFactoryNoiseGenerator> Generator;
		EPCGUtilsDynMeshPainterColorChannel Channels = EPCGUtilsDynMeshPainterColorChannel::All;
		TArray<FPCGUtilsDynMeshPainterValue> Values;
	};

	/** The registry handles RegisterConversions made, for UnregisterConversions. Game thread only. */
	TArray<FPCGUtilsConversionHandle>& PainterExNoiseConversionHandles()
	{
		static TArray<FPCGUtilsConversionHandle> Handles;
		return Handles;
	}
}

TSharedPtr<FPCGUtilsDynMeshPainterOperation> UPCGPainterExNoiseFactoryData::CreateOperationInternal() const
{
	return MakeShared<PCGPainterExNoisePrivate::FNoisePainterOperation>(this);
}

void UPCGPainterExNoiseFactoryData::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	// The noise definitions are inputs, so the provider records them as data dependencies of this factory.
	Super::AddToCrc(Ar, bFullDataCrc);
	if (bFullDataCrc)
	{
		uint8 TypeValue = static_cast<uint8>(ValueType);
		uint8 ChannelValue = static_cast<uint8>(PCGPainterExNoisePrivate::ToPainterChannels(ColorChannels));
		uint8 SpaceValue = static_cast<uint8>(Space);
		Ar << TypeValue;
		Ar << ChannelValue;
		Ar << SpaceValue;
	}
}

#if WITH_EDITOR
FText UPCGPainterExNoiseProviderSettings::GetUndecoratedNodeTitle() const
{
	return PCGPainterExNoisePrivate::PainterExNoiseTitle();
}

FText UPCGPainterExNoiseProviderSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Paints PCGEx noise per vertex: Uber Noise as a DynMesh Painter. Stacks the connected Noise3D definitions with "
		"their own weights and blend modes, exactly as Uber Noise does, and samples them at each vertex. Scalar paints "
		"the noise value; Color paints its RGBA. Wiring a noise onto a Painter pin inserts this node.");
}

bool UPCGPainterExNoiseProviderSettings::GetCompactNodeIcon(FName& OutCompactNodeIcon) const
{
	OutCompactNodeIcon = PCGNodeConstants::Icons::CompactNodeConvert;
	return true;
}
#endif

FName UPCGPainterExNoiseProviderSettings::GetMainOutputPin() const
{
	return PCGUtilsDynMeshPainterConstants::OutputPin;
}

const FPCGDataTypeBaseId& UPCGPainterExNoiseProviderSettings::GetFactoryTypeId() const
{
	return FPCGUtilsDynMeshPainterFactoryDataTypeInfo::AsId();
}

TArray<FPCGPinProperties> UPCGPainterExNoiseProviderSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	FPCGPinProperties& NoisesPin = Pins.Emplace_GetRef(PCGPainterExNoisePins::NoisesLabel, FPCGExDataTypeInfoNoise3D::AsId(), true, true);
	NoisesPin.SetRequiredPin();
#if WITH_EDITOR
	NoisesPin.Tooltip = LOCTEXT("NoisesTooltip",
		"PCGEx Noise3D definitions (the output of the Noise : nodes), stacked as Uber Noise stacks them: in Priority "
		"order, each with its own weight and blend mode.");
#endif
	return Pins;
}

UPCGUtilsDynMeshFactoryData* UPCGPainterExNoiseProviderSettings::CreateFactory(
	FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory) const
{
	using namespace PCGPainterExNoisePrivate;
	check(InContext);

	TArray<TObjectPtr<const UPCGExNoise3DFactoryData>> Noises;
	const TArray<FPCGTaggedData> Inputs = InContext->InputData.GetInputsByPin(PCGPainterExNoisePins::NoisesLabel);
	bool bAllInputsValid = true;
	for (int32 InputIndex = 0; InputIndex < Inputs.Num(); ++InputIndex)
	{
		const UPCGData* Data = Inputs[InputIndex].Data;
		if (const UPCGExNoise3DFactoryData* Noise = Cast<const UPCGExNoise3DFactoryData>(Data))
		{
			// As Uber Noise: the same definition wired twice counts once.
			Noises.AddUnique(Noise);
			continue;
		}
		bAllInputsValid = false;
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NotANoise",
			"{0}: input {1} on the {2} pin is a {3}; the pin takes PCGEx Noise3D definitions only."),
			PainterExNoiseTitle(), FText::AsNumber(InputIndex), FText::FromName(PCGPainterExNoisePins::NoisesLabel),
			FText::FromString(Data ? Data->GetClass()->GetName() : FString(TEXT("null data")))), InContext);
	}
	if (!bAllInputsValid)
	{
		return nullptr;
	}
	if (Noises.IsEmpty())
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("MissingNoises",
			"{0}: the {1} pin has no input; connect at least one PCGEx Noise3D definition."),
			PainterExNoiseTitle(), FText::FromName(PCGPainterExNoisePins::NoisesLabel)), InContext);
		return nullptr;
	}
	// Uber Noise's stacking order: stable by Priority, so equal priorities keep their pin order.
	Noises.StableSort([](const UPCGExNoise3DFactoryData& A, const UPCGExNoise3DFactoryData& B)
	{
		return A.Priority < B.Priority;
	});

	UPCGPainterExNoiseFactoryData* Factory = InFactory
		? Cast<UPCGPainterExNoiseFactoryData>(InFactory)
		: FPCGContext::NewObject_AnyThread<UPCGPainterExNoiseFactoryData>(InContext);
	if (!Factory)
	{
		return nullptr;
	}

	Factory->Priority = Priority;
	Factory->Noises = MoveTemp(Noises);
	Factory->ValueType = ValueType;
	Factory->ColorChannels = ColorChannels;
	Factory->Space = Space;
	return Super::CreateFactory(InContext, Factory);
}

void PCGPainterExNoise::RegisterConversions()
{
	using namespace PCGPainterExNoisePrivate;
	TArray<FPCGUtilsConversionHandle>& Handles = PainterExNoiseConversionHandles();
	if (!Handles.IsEmpty())
	{
		return;
	}

	// Into the Painter type (Paint Vertex Color, Painter | Blend and every other Painter pin) and into its parent,
	// the vertex value type (Displace and the other per-vertex amount pins), which a Painter also plugs into.
	for (const FPCGDataTypeBaseId& ToType : { FPCGUtilsDynMeshPainterFactoryDataTypeInfo::AsId(), FPCGUtilsDynMeshVertexValueFactoryDataTypeInfo::AsId() })
	{
		FPCGUtilsConversion Conversion;
		Conversion.FromType = FPCGExDataTypeInfoNoise3D::AsId();
		Conversion.ToType = ToType;
		Conversion.SettingsClass = UPCGPainterExNoiseProviderSettings::StaticClass();
		Conversion.Message = LOCTEXT("ConversionMessage", "Insert PainterEx | Noise to paint the noise");
		const FPCGUtilsConversionHandle Handle = PCGUtilsConversions::Register(MoveTemp(Conversion));
		if (Handle != 0)
		{
			Handles.Add(Handle);
		}
	}
}

void PCGPainterExNoise::UnregisterConversions()
{
	TArray<FPCGUtilsConversionHandle>& Handles = PCGPainterExNoisePrivate::PainterExNoiseConversionHandles();
	for (const FPCGUtilsConversionHandle Handle : Handles)
	{
		PCGUtilsConversions::Unregister(Handle);
	}
	Handles.Reset();
}

#undef LOCTEXT_NAMESPACE
