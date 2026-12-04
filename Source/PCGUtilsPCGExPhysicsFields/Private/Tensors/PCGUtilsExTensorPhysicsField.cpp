// Copyright Max Harris

#include "Tensors/PCGUtilsExTensorPhysicsField.h"

#include "PCGComponent.h"
#include "Containers/PCGExManagedObjects.h"
#include "Core/PCGExContext.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Metadata/Accessors/IPCGAttributeAccessor.h"
#include "Metadata/Accessors/PCGAttributeAccessorHelpers.h"
#include "Metadata/Accessors/PCGAttributeAccessorKeys.h"
#include "PCGExCoreMacros.h"
#include "PCGData.h"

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

	bool ReadFieldActors(const TArray<FPCGTaggedData>& Inputs, const UWorld* World, const FName AttributeName, FFieldActorReadResult& Out)
	{
		const FText AttributeText = FText::FromName(AttributeName);
		TSet<const AActor*> Seen;
		for (int32 InputIndex = 0; InputIndex < Inputs.Num(); ++InputIndex)
		{
			const UPCGData* Data = Inputs[InputIndex].Data;
			if (!Data)
			{
				continue;
			}

			FPCGAttributePropertyInputSelector Selector;
			Selector.Update(AttributeName.ToString());
			const TUniquePtr<const IPCGAttributeAccessor> Accessor = PCGAttributeAccessorHelpers::CreateConstAccessor(Data, Selector, /*bQuiet=*/true);
			const TUniquePtr<const IPCGAttributeAccessorKeys> Keys = PCGAttributeAccessorHelpers::CreateConstKeys(Data, Selector);
			if (!Accessor || !Keys)
			{
				Out.Error = FText::Format(
					LOCTEXT("MissingActorAttribute", "Field Actors input {0} ({1}) has no attribute '{2}' (Field Actor Reference Attribute). It must hold one actor reference per entry, as a soft object path or a string."),
					FText::AsNumber(InputIndex), FText::FromString(Data->GetClass()->GetName()), AttributeText);
				return false;
			}

			const uint16 Type = Accessor->GetUnderlyingType();
			const bool bIsPath = Type == PCG::Private::MetadataTypes<FSoftObjectPath>::Id;
			const bool bIsString = Type == PCG::Private::MetadataTypes<FString>::Id;
			if (!bIsPath && !bIsString)
			{
				Out.Error = FText::Format(
					LOCTEXT("WrongActorAttributeType", "Field Actors input {0}: attribute '{1}' is {2}; it must be a soft object path or a string."),
					FText::AsNumber(InputIndex), AttributeText, StaticEnum<EPCGMetadataTypes>()->GetDisplayNameTextByValue(Type));
				return false;
			}

			for (int32 Entry = 0; Entry < Keys->GetNum(); ++Entry)
			{
				FSoftObjectPath Path;
				if (bIsPath)
				{
					Accessor->Get<FSoftObjectPath>(Path, Entry, *Keys);
				}
				else
				{
					FString String;
					Accessor->Get<FString>(String, Entry, *Keys);
					Path = FSoftObjectPath(String);
				}

				if (Path.IsNull())
				{
					Out.Warnings.Add(FText::Format(LOCTEXT("EmptyActorReference", "Field Actors input {0}, entry {1}: '{2}' is empty. Skipped."),
						FText::AsNumber(InputIndex), FText::AsNumber(Entry), AttributeText));
					continue;
				}

				const UObject* Object = Path.ResolveObject();
				if (!Object)
				{
					Out.Warnings.Add(FText::Format(LOCTEXT("UnresolvedActorReference", "Field Actors input {0}, entry {1}: '{2}' does not resolve to a loaded object. Skipped."),
						FText::AsNumber(InputIndex), FText::AsNumber(Entry), FText::FromString(Path.ToString())));
					continue;
				}

				const AActor* Actor = Cast<AActor>(Object);
				if (!Actor)
				{
					Out.Warnings.Add(FText::Format(LOCTEXT("NotAnActor", "Field Actors input {0}, entry {1}: '{2}' is a {3}, not an actor. Skipped."),
						FText::AsNumber(InputIndex), FText::AsNumber(Entry), FText::FromString(Path.ToString()), FText::FromString(Object->GetClass()->GetName())));
					continue;
				}

				if (Actor->GetWorld() != World)
				{
					Out.Warnings.Add(FText::Format(LOCTEXT("OtherWorld", "Field Actors input {0}, entry {1}: actor '{2}' is in world '{3}', not in this PCG component's world '{4}'. Skipped."),
						FText::AsNumber(InputIndex), FText::AsNumber(Entry), FText::FromString(Actor->GetActorNameOrLabel()),
						FText::FromString(GetNameSafe(Actor->GetWorld())), FText::FromString(GetNameSafe(World))));
					continue;
				}

				bool bAlreadySeen = false;
				Seen.Add(Actor, &bAlreadySeen);
				if (bAlreadySeen)
				{
					Out.Repeats++; // A repeated reference is captured once.
				}
				else
				{
					Out.Actors.Add(Actor);
				}
			}
		}
		return true;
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
	Config.FieldActorReferenceAttribute = FieldActorReferenceAttribute;
	Config.MagnitudeScale = MagnitudeScale;
	Config.bNormalize = bNormalize;
	Config.NormalizedLength = NormalizedLength;
	Config.MinContribution = MinContribution;
	Config.EvaluationTime = EvaluationTime;
	Config.bAllowRandomFields = bAllowRandomFields;
	Config.MaxPlaySeconds = MaxPlaySeconds;
	Config.Mutations = Mutations;
	Config.PotencyValue.Input = EPCGExInputValueType::Constant;
	Config.WeightValue.Input = EPCGExInputValueType::Constant;
	return Config;
}

TArray<FPCGPinProperties> UPCGUtilsExCreateTensorPhysicsFieldSettings::InputPinProperties() const
{
	// Field Actors first: it is the data this tensor is made from. The base's Source Tensor Config pin follows.
	TArray<FPCGPinProperties> PinProperties;
	PCGEX_PIN_ANY(PCGUtilsExTensorPhysicsField::FieldActorsPinLabel,
		"The field source actors: points or attribute sets with one actor reference per entry, in the Field Actor Reference Attribute. The only source of field actors; the node does not search the world.",
		Required)
	PinProperties.Append(Super::InputPinProperties());
	return PinProperties;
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
	if (Config.FieldActorReferenceAttribute.IsNone())
	{
		PCGE_LOG_C(Error, GraphAndLog, InContext, LOCTEXT("NoReferenceAttribute", "Field Actor Reference Attribute is None. Set the attribute on the Field Actors data that holds the actor references."));
		return nullptr;
	}

	const UWorld* World = InContext->ExecutionSource.IsValid() ? InContext->ExecutionSource->GetExecutionState().GetWorld() : nullptr;
	if (!World)
	{
		PCGE_LOG_C(Error, GraphAndLog, InContext, LOCTEXT("NoWorld", "Tensor : Physics Field has no world to resolve the Field Actors references in."));
		return nullptr;
	}

	// The fields come only from the actors handed in on the pin. With none, the tensor is valid and gives no samples.
	PCGUtilsExTensorPhysicsField::FFieldActorReadResult Read;
	const bool bRead = PCGUtilsExTensorPhysicsField::ReadFieldActors(
		InContext->InputData.GetInputsByPin(PCGUtilsExTensorPhysicsField::FieldActorsPinLabel), World, Config.FieldActorReferenceAttribute, Read);
	if (!bRead)
	{
		PCGE_LOG_C(Error, GraphAndLog, InContext, Read.Error);
		return nullptr;
	}
	constexpr int32 MaxWarnings = 10; // Per-entry warnings past this are only counted.
	for (int32 Index = 0; Index < FMath::Min(Read.Warnings.Num(), MaxWarnings); ++Index)
	{
		PCGE_LOG_C(Warning, GraphAndLog, InContext, Read.Warnings[Index]);
	}
	if (Read.Warnings.Num() > MaxWarnings)
	{
		PCGE_LOG_C(Warning, GraphAndLog, InContext, FText::Format(LOCTEXT("MoreWarnings", "{0} more Field Actors entries were skipped (warnings not shown)."), FText::AsNumber(Read.Warnings.Num() - MaxWarnings)));
	}

	// Each actor decides its own field: all of its Linear Force and Linear Velocity vector fields are sampled.
	const TSharedPtr<PCGUtilsPhysicsFields::FFieldSnapshot> Snapshot = MakeShared<PCGUtilsPhysicsFields::FFieldSnapshot>();
	Snapshot->EvaluationTime = Config.EvaluationTime;
	Snapshot->MinContribution = Config.MinContribution;

	PCGUtilsPhysicsFields::FPlayCaptureOptions Options;
	Options.MaxPlaySeconds = Config.MaxPlaySeconds;
	Options.bAllowRandom = Config.bAllowRandomFields;

	PCGUtilsPhysicsFields::FCaptureReport Report;
	PCGUtilsPhysicsFields::CaptureActorsAtPlay(Read.Actors, Options, *Snapshot, Report);

	// One diagnostic per generation, never per probe. A warning only when actors were handed in and gave nothing.
	if (Report.Actors > 0 && Snapshot->Num() == 0)
	{
		PCGE_LOG_C(Warning, GraphAndLog, InContext, FText::Format(LOCTEXT("NoCommands", "None of the {0} field actor(s) sent a Linear Force or Linear Velocity vector field. The tensor gives no samples. {1}"),
			FText::AsNumber(Report.Actors), FText::FromString(Report.Summary())));
	}
	else
	{
		PCGE_LOG_C(Log, LogOnly, InContext, FText::FromString(Report.Summary()));
	}

	NewFactory->Snapshot = Snapshot;
	Config.Init(InContext);
	NewFactory->BaseConfig = Config;
	return NewFactory;
}

#undef LOCTEXT_NAMESPACE
