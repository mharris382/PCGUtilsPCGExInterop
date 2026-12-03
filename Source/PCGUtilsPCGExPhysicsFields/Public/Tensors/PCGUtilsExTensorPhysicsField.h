// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Core/PCGExTensor.h"
#include "Core/PCGExTensorFactoryProvider.h"
#include "Core/PCGExTensorOperation.h"
#include "Fields/PCGUtilsPhysicsFieldSnapshot.h"
#include "PCGData.h"

#include "PCGUtilsExTensorPhysicsField.generated.h"

/** Where the Physics Field tensor gets its field source actors from. */
UENUM(BlueprintType)
enum class EPCGUtilsFieldActorSource : uint8
{
	/** Actor references arriving on the Field Actors input pin (for example from Get Actor Property or a graph parameter). */
	InputPin UMETA(DisplayName="Field Actors Pin"),
	/** Every actor in the world carrying Field Actor Tag. The Field Actors pin is ignored. */
	ActorTag UMETA(DisplayName="Actor Tag")
};

namespace PCGUtilsExTensorPhysicsField
{
	/** Label of the input pin carrying references to the field source actors. */
	const FName FieldActorsPinLabel = FName(TEXT("Field Actors"));
}

/** Settings shared by the Physics Field tensor's node, factory and operation. */
USTRUCT(BlueprintType)
struct PCGUTILSPCGEXPHYSICSFIELDS_API FPCGUtilsExTensorPhysicsFieldConfig : public FPCGExTensorConfigBase
{
	GENERATED_BODY()

	FPCGUtilsExTensorPhysicsFieldConfig()
		: FPCGExTensorConfigBase(false, true)
	{
	}

	/** Where the field source actors come from: the Field Actors pin, or an actor tag. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings)
	EPCGUtilsFieldActorSource FieldActorSource = EPCGUtilsFieldActorSource::InputPin;

	/** Attribute on the Field Actors pin data holding the actor references (soft object path or string). Required when Field Actor Source is Field Actors Pin. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(EditCondition="FieldActorSource==EPCGUtilsFieldActorSource::InputPin", EditConditionHides))
	FName FieldActorReferenceAttribute = FName(TEXT("ActorReference"));

	/** Actors carrying this actor tag are the field sources, when Field Actor Source is Actor Tag. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(EditCondition="FieldActorSource==EPCGUtilsFieldActorSource::ActorTag", EditConditionHides))
	FName FieldActorTag = FName(TEXT("PCGPhysicsField"));

	/** Which vector physics target to sample. Commands for other targets are ignored. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings)
	EPCGUtilsFieldVectorTarget FieldTarget = EPCGUtilsFieldVectorTarget::LinearVelocity;

	/** Sample the construction fields registered on Field System components (Add Construction Field in a construction script). */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings)
	bool bConstructionFields = true;

	/** Adapter: also sample field node component graphs that have no registered command, as the selected target. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings)
	EPCGUtilsFieldNodeRootMode FieldNodeRoots = EPCGUtilsFieldNodeRootMode::Off;

	/** Component tag marking a field node component as a graph root, when Field Node Roots is Tagged Components. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(EditCondition="FieldNodeRoots==EPCGUtilsFieldNodeRootMode::TaggedComponents", EditConditionHides))
	FName FieldRootComponentTag = FName(TEXT("PCGFieldRoot"));

	/** Multiplies the summed field vector (raw field units, e.g. cm/s for velocity) into tensor direction-and-size. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings)
	double MagnitudeScale = 1.0;

	/** Replace the summed vector's length with Normalized Length, keeping only its direction. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(InlineEditConditionToggle))
	bool bNormalize = false;

	/** Length of the tensor sample when Normalize is on. Magnitude Scale is not applied then. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(EditCondition="bNormalize"))
	double NormalizedLength = 1.0;

	/** A field contributes at a probe when its own vector is longer than this (raw field units). Below it, it counts as no influence. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, AdvancedDisplay, meta=(ClampMin="0"))
	double MinContribution = 1e-3;

	/** Seconds since field creation passed to the field graph. Only time-dependent nodes (Wave Scalar) read it. Fixed so results repeat. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, AdvancedDisplay)
	float EvaluationTime = 0.f;

	/** Sample graphs containing a Random Vector node. Their values change on every probe and every run. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, AdvancedDisplay)
	bool bAllowRandomFields = false;
};

namespace PCGUtilsExTensorPhysicsField
{
	/** Turns a field sample into a tensor sample: scale or normalize, rotation from direction, weight, then mutations. */
	PCGUTILSPCGEXPHYSICSFIELDS_API PCGExTensor::FTensorSample MakeTensorSample(
		const PCGUtilsPhysicsFields::FFieldSample& InField, const FPCGUtilsExTensorPhysicsFieldConfig& InConfig, const FTransform& InProbe);

	/** What ReadFieldActors found: resolved actors in input order, skipped entries, and the error that stopped it. */
	struct FFieldActorReadResult
	{
		TArray<const AActor*> Actors;
		TArray<FText> Warnings;
		int32 Repeats = 0;
		FText Error;
	};

	/**
	 * Game thread. Reads one actor reference per entry (soft object path or string) from AttributeName on every input,
	 * resolving each to an actor in World. Entries that are empty, unresolved, not actors or in another world are
	 * skipped with a warning naming the input index, entry index and value; a repeated actor is kept once. Returns
	 * false, with OutResult.Error, when an input lacks the attribute or it has another type.
	 */
	PCGUTILSPCGEXPHYSICSFIELDS_API bool ReadFieldActors(const TArray<FPCGTaggedData>& Inputs, const UWorld* World, FName AttributeName, FFieldActorReadResult& OutResult);
}

/** Samples a captured physics field snapshot. Thread safe: the snapshot is immutable. */
class PCGUTILSPCGEXPHYSICSFIELDS_API FPCGUtilsExTensorPhysicsFieldOperation : public PCGExTensorOperation
{
public:
	FPCGUtilsExTensorPhysicsFieldConfig Config;
	TSharedPtr<const PCGUtilsPhysicsFields::FFieldSnapshot> Snapshot;

	virtual PCGExTensor::FTensorSample Sample(int32 InSeedIndex, const FTransform& InProbe) const override;
};

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGEx|Data")
class PCGUTILSPCGEXPHYSICSFIELDS_API UPCGUtilsExTensorPhysicsFieldFactory : public UPCGExTensorFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FPCGUtilsExTensorPhysicsFieldConfig Config;

	/** Owned native copies of the selected fields, captured on the game thread when the node ran. */
	TSharedPtr<const PCGUtilsPhysicsFields::FFieldSnapshot> Snapshot;

	virtual TSharedPtr<PCGExTensorOperation> CreateOperation(FPCGExContext* InContext) const override;
};

/**
 * Tensor : Physics Field. Samples Chaos physics fields (Field System actors in the level) as a PCGEx tensor.
 * Fields are captured as native field graphs when the node runs and evaluated analytically per probe; nothing is
 * simulated or dispatched to a solver. Overlapping fields add up. Probes no field reaches give no sample, so
 * extrusion stops there.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGEx|Tensors|Params",
	meta=(Keywords="tensor chaos physics field system master field velocity force flow vector"))
class PCGUTILSPCGEXPHYSICSFIELDS_API UPCGUtilsExCreateTensorPhysicsFieldSettings : public UPCGExTensorFactoryProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	PCGEX_NODE_INFOS(TensorPhysicsField, "Tensor : Physics Field",
		"Samples Chaos physics fields (construction fields, or field node graphs) from the actors on the Field Actors pin, or from tagged actors, as a tensor. Re-captures the fields every time the node runs.")
#endif

	/** Base weight of this tensor when a sampler blends several tensors. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(PCG_Overridable))
	double TensorWeight = 1;

	/** Where the field source actors come from. Field Actors Pin: the actor references connected to the Field Actors pin. Actor Tag: every actor in the world with Field Actor Tag. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(PCG_NotOverridable))
	EPCGUtilsFieldActorSource FieldActorSource = EPCGUtilsFieldActorSource::InputPin;

	/**
	 * Attribute read from every data on the Field Actors pin: one actor reference per entry (point or attribute set row).
	 * Type: soft object path or string holding an actor path. Required when Field Actor Source is Field Actors Pin.
	 * "ActorReference" matches what Get Actor Data (Get Actor References mode) writes; for Get Actor Property use the property's name.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(PCG_Overridable, EditCondition="FieldActorSource==EPCGUtilsFieldActorSource::InputPin", EditConditionHides))
	FName FieldActorReferenceAttribute = FName(TEXT("ActorReference"));

	/** Actors carrying this actor tag are the field sources, when Field Actor Source is Actor Tag. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(PCG_Overridable, EditCondition="FieldActorSource==EPCGUtilsFieldActorSource::ActorTag", EditConditionHides))
	FName FieldActorTag = FName(TEXT("PCGPhysicsField"));

	/** Which vector physics target to sample. Commands for other targets are ignored. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(PCG_Overridable))
	EPCGUtilsFieldVectorTarget FieldTarget = EPCGUtilsFieldVectorTarget::LinearVelocity;

	/** Sample the construction fields registered on Field System components (Add Construction Field in a construction script). */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(PCG_Overridable))
	bool bConstructionFields = true;

	/** Adapter: also sample field node component graphs that have no registered command, as the selected target. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(PCG_Overridable))
	EPCGUtilsFieldNodeRootMode FieldNodeRoots = EPCGUtilsFieldNodeRootMode::Off;

	/** Component tag marking a field node component as a graph root, when Field Node Roots is Tagged Components. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(PCG_Overridable, EditCondition="FieldNodeRoots==EPCGUtilsFieldNodeRootMode::TaggedComponents", EditConditionHides))
	FName FieldRootComponentTag = FName(TEXT("PCGFieldRoot"));

	/** Multiplies the summed field vector (raw field units, e.g. cm/s for velocity) into tensor direction-and-size. Extrude Tensors normalizes steps by default, so this matters when blending with other tensors or with normalization off. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(PCG_Overridable))
	double MagnitudeScale = 1.0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(PCG_NotOverridable, InlineEditConditionToggle))
	bool bNormalize = false;

	/** Replace the summed vector's length with this, keeping only its direction. Magnitude Scale is not applied then. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(PCG_Overridable, EditCondition="bNormalize"))
	double NormalizedLength = 1.0;

	/** A field contributes at a probe when its own vector is longer than this (raw field units). */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, AdvancedDisplay, meta=(PCG_Overridable, ClampMin="0"))
	double MinContribution = 1e-3;

	/** Seconds since field creation passed to the field graph (only Wave Scalar reads it). */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, AdvancedDisplay, meta=(PCG_Overridable))
	float EvaluationTime = 0.f;

	/** Sample graphs containing a Random Vector node (not repeatable). */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, AdvancedDisplay, meta=(PCG_NotOverridable))
	bool bAllowRandomFields = false;

	/** Tensor mutations settings. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(PCG_Overridable, DisplayName="Sampling Mutations"))
	FPCGExTensorSamplingMutationsDetails Mutations;

	/** Copies the settings above into a tensor config. */
	FPCGUtilsExTensorPhysicsFieldConfig MakeConfig() const;

	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual UPCGExFactoryData* CreateFactory(FPCGExContext* InContext, UPCGExFactoryData* InFactory) const override;

protected:
	/** The output depends on level actors PCG does not track; capture again on every run. */
	virtual bool IsCacheable() const override { return false; }
};
