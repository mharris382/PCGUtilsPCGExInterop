// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Core/PCGExTensor.h"
#include "Core/PCGExTensorFactoryProvider.h"
#include "Core/PCGExTensorOperation.h"
#include "Fields/PCGUtilsPhysicsFieldSnapshot.h"
#include "PCGData.h"

#include "PCGUtilsExTensorPhysicsField.generated.h"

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

	/** Attribute on the Field Actors pin data holding the actor references (soft object path or string). Required. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings)
	FName FieldActorReferenceAttribute = FName(TEXT("ActorReference"));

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

	/** Sample fields containing a Random Vector node (e.g. a Master Field with noise). Their values change on every probe and every run. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, AdvancedDisplay)
	bool bAllowRandomFields = true;

	/** How long (game seconds) the hidden copy of a field actor is played while it has sent no field yet. Raise it for fields activated after a longer delay. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, AdvancedDisplay, meta=(ClampMin="0"))
	float MaxPlaySeconds = 5.f;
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
 * Tensor : Physics Field. Samples the Chaos physics fields of field system actors as a PCGEx tensor.
 * The node takes actor references on its Field Actors pin and asks each actor what it sends to Chaos: a hidden copy
 * of the actor is played in a private world (BeginPlay, Tick, Delay) and the Linear Force and Linear Velocity vector
 * fields it dispatches are recorded. The actor's own settings decide the field; the node has none for it. The
 * recorded fields are then evaluated analytically per probe; the level is never played or simulated. Overlapping
 * fields add up. Probes no field reaches give no sample, so extrusion stops there.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGEx|Tensors|Params",
	meta=(Keywords="tensor chaos physics field system master field velocity force flow vector"))
class PCGUTILSPCGEXPHYSICSFIELDS_API UPCGUtilsExCreateTensorPhysicsFieldSettings : public UPCGExTensorFactoryProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	PCGEX_NODE_INFOS(TensorPhysicsField, "Tensor : Physics Field",
		"Samples the Chaos physics fields of the field system actors on the Field Actors pin as a tensor: whatever Linear Force and Linear Velocity vector fields each actor sends to Chaos at play. Re-captures the fields every time the node runs.")
#endif

	/** Base weight of this tensor when a sampler blends several tensors. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(PCG_Overridable))
	double TensorWeight = 1;

	/**
	 * Attribute read from every data on the Field Actors pin: one actor reference per entry (point or attribute set row).
	 * Type: soft object path or string holding an actor path. Required.
	 * "ActorReference" matches what Get Actor Data (Get Actor References mode) writes; for Get Actor Property use the property's name.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(PCG_Overridable))
	FName FieldActorReferenceAttribute = FName(TEXT("ActorReference"));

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

	/** Sample fields containing a Random Vector node (e.g. a Master Field with noise). Their values change on every probe and every run. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, AdvancedDisplay, meta=(PCG_NotOverridable))
	bool bAllowRandomFields = true;

	/** How long (game seconds) the hidden copy of a field actor is played while it has sent no field yet. Raise it for fields activated after a longer delay. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, AdvancedDisplay, meta=(PCG_Overridable, ClampMin="0"))
	float MaxPlaySeconds = 5.f;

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
