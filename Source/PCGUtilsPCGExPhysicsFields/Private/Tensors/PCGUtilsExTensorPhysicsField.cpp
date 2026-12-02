// Copyright Max Harris

#include "Tensors/PCGUtilsExTensorPhysicsField.h"

#include "PCGComponent.h"
#include "Containers/PCGExManagedObjects.h"
#include "Core/PCGExContext.h"
#include "Engine/World.h"

#define LOCTEXT_NAMESPACE "PCGUtilsExTensorPhysicsField"

namespace PCGUtilsExTensorPhysicsField
{
	PCGExTensor::FTensorSample MakeTensorSample(const PCGUtilsPhysicsFields::FFieldSample& InField, const FPCGUtilsExTensorPhysicsFieldConfig& InConfig, const FTransform& InProbe)
	{
		// No field reached the probe: Effectors stays 0, so samplers skip this tensor and extrusion can stop.
		if (InField.Contributions == 0)
		{
			return PCGExTensor::FTensorSample();
		}

		FVector Vector = InField.Sum;
		if (InConfig.bNormalize)
		{
			Vector = Vector.GetSafeNormal() * InConfig.NormalizedLength;
		}
		else
		{
			Vector *= InConfig.MagnitudeScale;
		}

		// Fields that cancel still count as influence: a zero vector with Effectors > 0 (no NaN rotation).
		PCGExTensor::FTensorSample Sample;
		Sample.DirectionAndSize = Vector;
		Sample.Rotation = Vector.IsNearlyZero() ? FQuat::Identity : FRotationMatrix::MakeFromX(Vector.GetSafeNormal()).ToQuat();
		Sample.Effectors = InField.Contributions;
		Sample.Weight = InConfig.TensorWeight;

		return InConfig.Mutations.Mutate(InProbe, Sample);
	}
}

PCGExTensor::FTensorSample FPCGUtilsExTensorPhysicsFieldOperation::Sample(const int32 InSeedIndex, const FTransform& InProbe) const
{
	if (!Snapshot.IsValid())
	{
		return PCGExTensor::FTensorSample();
	}
	return PCGUtilsExTensorPhysicsField::MakeTensorSample(Snapshot->Evaluate(InProbe.GetLocation()), Config, InProbe);
}

TSharedPtr<PCGExTensorOperation> UPCGUtilsExTensorPhysicsFieldFactory::CreateOperation(FPCGExContext* InContext) const
{
	TSharedPtr<FPCGUtilsExTensorPhysicsFieldOperation> NewOperation = MakeShared<FPCGUtilsExTensorPhysicsFieldOperation>();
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

FPCGUtilsExTensorPhysicsFieldConfig UPCGUtilsExCreateTensorPhysicsFieldSettings::MakeConfig() const
{
	FPCGUtilsExTensorPhysicsFieldConfig Config;
	Config.TensorWeight = TensorWeight;
	Config.FieldActorTag = FieldActorTag;
	Config.FieldTarget = FieldTarget;
	Config.bConstructionFields = bConstructionFields;
	Config.FieldNodeRoots = FieldNodeRoots;
	Config.FieldRootComponentTag = FieldRootComponentTag;
	Config.MagnitudeScale = MagnitudeScale;
	Config.bNormalize = bNormalize;
	Config.NormalizedLength = NormalizedLength;
	Config.MinContribution = MinContribution;
	Config.EvaluationTime = EvaluationTime;
	Config.bAllowRandomFields = bAllowRandomFields;
	Config.Mutations = Mutations;
	Config.PotencyValue.Input = EPCGExInputValueType::Constant;
	Config.WeightValue.Input = EPCGExInputValueType::Constant;
	return Config;
}

UPCGExFactoryData* UPCGUtilsExCreateTensorPhysicsFieldSettings::CreateFactory(FPCGExContext* InContext, UPCGExFactoryData* InFactory) const
{
	// The factory provider element runs on the main thread; capture reads actors and components.
	if (!IsInGameThread())
	{
		PCGE_LOG_C(Error, GraphAndLog, InContext, LOCTEXT("NotGameThread", "Tensor : Physics Field must capture fields on the game thread."));
		return nullptr;
	}

	UPCGUtilsExTensorPhysicsFieldFactory* NewFactory = InContext->ManagedObjects->New<UPCGUtilsExTensorPhysicsFieldFactory>();
	NewFactory->Config = MakeConfig();
	Super::CreateFactory(InContext, NewFactory); // Parent Tensor pin may override settings before capture

	FPCGUtilsExTensorPhysicsFieldConfig& Config = NewFactory->Config;
	if (Config.FieldActorTag.IsNone())
	{
		PCGE_LOG_C(Error, GraphAndLog, InContext, LOCTEXT("NoTag", "Field Actor Tag is None. Set the actor tag that marks the field source actors."));
		return nullptr;
	}
	if (Config.FieldNodeRoots == EPCGUtilsFieldNodeRootMode::TaggedComponents && Config.FieldRootComponentTag.IsNone())
	{
		PCGE_LOG_C(Error, GraphAndLog, InContext, LOCTEXT("NoRootTag", "Field Node Roots is Tagged Components but Field Root Component Tag is None."));
		return nullptr;
	}

	const UWorld* World = InContext->ExecutionSource.IsValid() ? InContext->ExecutionSource->GetExecutionState().GetWorld() : nullptr;
	if (!World)
	{
		PCGE_LOG_C(Error, GraphAndLog, InContext, LOCTEXT("NoWorld", "Tensor : Physics Field has no world to find field actors in."));
		return nullptr;
	}

	const TSharedPtr<PCGUtilsPhysicsFields::FFieldSnapshot> Snapshot = MakeShared<PCGUtilsPhysicsFields::FFieldSnapshot>(PCGUtilsPhysicsFields::ToPhysicsType(Config.FieldTarget));
	Snapshot->EvaluationTime = Config.EvaluationTime;
	Snapshot->MinContribution = Config.MinContribution;

	PCGUtilsPhysicsFields::FCaptureOptions Options;
	Options.ActorTag = Config.FieldActorTag;
	Options.bConstructionFields = Config.bConstructionFields;
	Options.RootMode = Config.FieldNodeRoots;
	Options.RootComponentTag = Config.FieldRootComponentTag;
	Options.bAllowRandom = Config.bAllowRandomFields;

	PCGUtilsPhysicsFields::FCaptureReport Report;
	PCGUtilsPhysicsFields::CaptureWorld(World, Options, *Snapshot, Report);

	// One diagnostic per generation, never per probe.
	if (Report.Actors == 0)
	{
		PCGE_LOG_C(Warning, GraphAndLog, InContext, FText::Format(LOCTEXT("NoActors", "No actor in the world has the tag '{0}'. The tensor gives no samples."), FText::FromName(Config.FieldActorTag)));
	}
	else if (Snapshot->Num() == 0)
	{
		PCGE_LOG_C(Warning, GraphAndLog, InContext, FText::Format(LOCTEXT("NoCommands", "No vector field for the selected target was captured. {0}"), FText::FromString(Report.Summary())));
	}
	else if (!Report.Notes.IsEmpty())
	{
		PCGE_LOG_C(Log, LogOnly, InContext, FText::FromString(Report.Summary()));
	}

	NewFactory->Snapshot = Snapshot;
	Config.Init(InContext);
	NewFactory->BaseConfig = Config;
	return NewFactory;
}

#undef LOCTEXT_NAMESPACE
