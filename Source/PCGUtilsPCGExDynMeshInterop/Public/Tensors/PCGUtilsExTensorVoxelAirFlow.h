// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Core/PCGExTensor.h"
#include "Core/PCGExTensorFactoryProvider.h"
#include "Core/PCGExTensorOperation.h"
#include "Details/PCGUtilsInputShorthands.h"
#include "Elements/PCGVoxelCellProperties.h"
#include "Tensors/PCGUtilsExVoxelAirFlowSolver.h"
#include "Voxel/PCGVoxelGrid.h"

#include "PCGUtilsExTensorVoxelAirFlow.generated.h"

namespace PCGUtilsExTensorVoxelAirFlow
{
	/** First input pin: the voxel sets the wind blows past. */
	const FName VoxelsPinLabel = FName(TEXT("Voxels"));
	/** Optional input pin: flow source points. */
	const FName SourcesPinLabel = FName(TEXT("Sources"));
}

/**
 * Settings shared by the Voxel Air Flow tensor's node, factory and operation. The solve settings are the old
 * Voxel | Air Flow node's; the sampling settings are new.
 */
USTRUCT(BlueprintType)
struct PCGUTILSPCGEXDYNMESHINTEROP_API FPCGUtilsExTensorVoxelAirFlowConfig : public FPCGExTensorConfigBase
{
	GENERATED_BODY()

	FPCGUtilsExTensorVoxelAirFlowConfig();

	// ---- Grid ----

	/** How each voxel set is read: cell size, grid placement, chunks, and what to do with points that break the contract. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Grid")
	FPCGVoxelGridReadSettings Grid;

	// ---- Wind ----

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Wind")
	FPCGUtilsInputShorthandVector Wind;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Wind")
	EPCGVoxelDirectionSpace WindSpace = EPCGVoxelDirectionSpace::World;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Wind")
	double WakeLength = 6.0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Wind")
	double WakeStrength = 0.8;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Wind")
	double TurbulenceStrength = 0.0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Wind")
	double TurbulenceSize = 800.0;

	// ---- Sources ----

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sources")
	FName ForceAttribute = TEXT("FlowForce");

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sources")
	EPCGUtilsExAirFlowSourceSpace ForceSpace = EPCGUtilsExAirFlowSourceSpace::World;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sources")
	FName OutflowAttribute = TEXT("FlowOutflow");

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sources")
	FName SwirlAttribute = TEXT("FlowSwirl");

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sources")
	bool bRadiusFromBounds = true;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sources")
	FName RadiusAttribute = TEXT("FlowRadius");

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sources")
	EPCGUtilsExAirFlowFalloff SourceFalloff = EPCGUtilsExAirFlowFalloff::Smooth;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sources")
	double SourceStrength = 1.0;

	// ---- Air ----

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Air")
	int32 AirCellVoxels = 1;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Air")
	double SolidFraction = 0.0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Air")
	int32 Padding = 4;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Air")
	bool bGroundAtBottom = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Air")
	int32 MaxAirCells = 4000000;

	// ---- Solve ----

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Solve")
	int32 SmoothPasses = 2;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Solve")
	int32 MaxIterations = 300;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Solve")
	double Tolerance = 0.001;

	// ---- Sampling ----

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sampling")
	EPCGUtilsExAirFlowSampling Sampling = EPCGUtilsExAirFlowSampling::Nearest;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sampling")
	int32 MaxDistance = 0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sampling")
	bool bNormalize = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sampling")
	double NormalizedLength = 1.0;
};

/** The solved air of every voxel set on the Voxels pin. Immutable once the node has run; shared by every operation. */
struct PCGUTILSPCGEXDYNMESHINTEROP_API FPCGUtilsExVoxelAirFlowSnapshot
{
	TArray<PCGUtilsExVoxelAirFlow::FFlowField> Fields;
};

namespace PCGUtilsExTensorVoxelAirFlow
{
	/**
	 * The tensor sample at a world position: the summed flow of every set whose air reaches it, times Potency (or
	 * normalized to Normalized Length, times Potency), with Effectors = the number of sets that contributed and
	 * Weight = Tensor Weight, then the sampling mutations. No set reaches it: an empty sample (Effectors 0).
	 */
	PCGUTILSPCGEXDYNMESHINTEROP_API PCGExTensor::FTensorSample SampleSnapshot(
		const FPCGUtilsExVoxelAirFlowSnapshot& InSnapshot, const FPCGUtilsExTensorVoxelAirFlowConfig& InConfig, const FTransform& InProbe);
}

/** Samples the solved air of a Voxel Air Flow tensor. Thread safe: the snapshot is immutable. */
class PCGUTILSPCGEXDYNMESHINTEROP_API FPCGUtilsExTensorVoxelAirFlowOperation : public PCGExTensorOperation
{
public:
	FPCGUtilsExTensorVoxelAirFlowConfig Config;
	TSharedPtr<const FPCGUtilsExVoxelAirFlowSnapshot> Snapshot;

	virtual PCGExTensor::FTensorSample Sample(int32 InSeedIndex, const FTransform& InProbe) const override;
};

UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGEx|Data")
class PCGUTILSPCGEXDYNMESHINTEROP_API UPCGUtilsExTensorVoxelAirFlowFactory : public UPCGExTensorFactoryData
{
	GENERATED_BODY()

public:
	UPROPERTY()
	FPCGUtilsExTensorVoxelAirFlowConfig Config;

	/** Seeds the turbulence; the node's seed, taken when the node ran. */
	int32 Seed = 0;

	/** The solved air, made once in Prepare (when the node runs) and never changed after. */
	TSharedPtr<const FPCGUtilsExVoxelAirFlowSnapshot> Snapshot;

	virtual TSharedPtr<PCGExTensorOperation> CreateOperation(FPCGExContext* InContext) const override;

protected:
	virtual bool WantsPreparation(FPCGExContext* InContext) override { return true; }
	virtual PCGExFactories::EPreparationResult InitInternalData(FPCGExContext* InContext) override;
};

/**
 * Tensor : Voxel Air Flow. Wind blowing past voxel sets, as a tensor. The air around each set is cut into air cells
 * and a smooth flow is solved that goes around the solid cells instead of through them: it speeds up over tops and
 * round corners, slows in front of walls, and is weaker in the wind shadow behind solids. Optional turbulence adds
 * swirls and points on Sources add fans, vents, suction and vortices. The flow is solved once, when the node runs;
 * each probe then reads the air cell it is in. Probes outside the air, or in a solid or sealed cell, get no sample.
 *
 * The solve is potential flow plus a wind shadow, not a fluid simulation (no vortex shedding, no time). It was the
 * Voxel | Air Flow node of PCGUtils until 2026-12-03.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGEx|Tensors|Params",
	meta=(Keywords="tensor voxel voxels air flow wind field vector velocity breeze drift shelter wake turbulence curl"))
class PCGUTILSPCGEXDYNMESHINTEROP_API UPCGUtilsExCreateTensorVoxelAirFlowSettings : public UPCGExTensorFactoryProviderSettings
{
	GENERATED_BODY()

public:
	UPCGUtilsExCreateTensorVoxelAirFlowSettings();

#if WITH_EDITOR
	PCGEX_NODE_INFOS(TensorVoxelAirFlow, "Tensor : Voxel Air Flow",
		"Wind blowing past the voxel sets on the Voxels pin, as a tensor: a smooth flow that goes around solid cells, speeds up over tops and corners and is weaker in wind shadows, with optional turbulence. Points on Sources add fans, vents, suction and vortices. Solved once when the node runs; a probe reads the air cell it is in, and gets nothing outside the air or inside a solid or sealed cell.")
	virtual TArray<FPCGSettingsOverridableParam> GatherOverridableParams() const override;
#endif
	virtual bool UseSeed() const override { return true; }

	// ---- Tensor ----

	/** Base weight of this tensor when a sampler blends several tensors. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(PCG_Overridable))
	double TensorWeight = 1;

	/**
	 * Multiplies the flow vector (in Wind's unit, e.g. cm/s) into the tensor's direction-and-size. Extrude Tensors
	 * normalizes steps by default, so this matters when blending with other tensors or with normalization off.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(PCG_Overridable))
	double Potency = 1;

	/** Tensor mutations settings. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Settings, meta=(PCG_Overridable, DisplayName="Sampling Mutations"))
	FPCGExTensorSamplingMutationsDetails Mutations;

	// ---- Sampling ----

	/** Nearest (default): the flow of the air cell the probe is in. Trilinear: blended from the eight air cells around it, leaving out solid, sealed and too-far cells. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sampling", meta=(PCG_Overridable))
	EPCGUtilsExAirFlowSampling Sampling = EPCGUtilsExAirFlowSampling::Nearest;

	/** Only air cells at most this many face steps from a solid air cell give a sample (1 = touching). 0 (default): every air cell. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sampling", meta=(PCG_Overridable, ClampMin="0"))
	int32 MaxDistance = 0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sampling", meta=(PCG_NotOverridable, InlineEditConditionToggle))
	bool bNormalize = false;

	/** Replace the flow vector's length with this, keeping only its direction (then times Potency). A cell with no flow still gives a zero sample. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sampling", meta=(PCG_Overridable, EditCondition="bNormalize"))
	double NormalizedLength = 1.0;

	// ---- Grid ----

	/** How each voxel set on the Voxels pin is read: cell size, grid placement, chunks, and what to do with points that break the contract. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Grid", meta=(PCG_Overridable))
	FPCGVoxelGridReadSettings Grid;

	// ---- Wind ----

	/**
	 * The wind far from the solids: its direction, with its length as the speed (any unit; the flow comes out in the
	 * same unit). May be zero only when the Sources pin has data (sources alone drive the air). @Data mode reads a
	 * Vector attribute (default @Data.Wind) from each voxel set; required in that mode.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Wind", meta=(PCG_Overridable))
	FPCGUtilsInputShorthandVector Wind;

	/** The axes Wind is given in. World (default) or the set's grid axes. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Wind", meta=(PCG_Overridable))
	EPCGVoxelDirectionSpace WindSpace = EPCGVoxelDirectionSpace::World;

	/**
	 * How far behind a solid its wind shadow reaches, in air cells. Air in the shadow starts with less wind (Wake
	 * Strength), and the solve then sends that air over and around instead. 0 turns shadows off.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Wind", meta=(PCG_Overridable, ClampMin="0"))
	double WakeLength = 6.0;

	/** How much wind is taken away right behind a solid (0 none, 1 all), fading to none at Wake Length. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Wind", meta=(PCG_Overridable, ClampMin="0", ClampMax="1"))
	double WakeStrength = 0.8;

	/** Swirl strength, as a fraction of the wind speed (or of the strongest source when there is no wind). 0 (default) is no turbulence. Seeded by the node seed. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Wind", meta=(PCG_Overridable, ClampMin="0"))
	double TurbulenceStrength = 0.0;

	/** Rough size of one swirl, in world units (grid space). Must be greater than 0 when Turbulence Strength is on. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Wind", meta=(PCG_Overridable, ClampMin="0", EditCondition="TurbulenceStrength > 0"))
	double TurbulenceSize = 800.0;

	// ---- Sources ----

	/**
	 * Sources pin. Optional point attribute (Vector): a push along this vector (fan, jet), in Force Space, with its
	 * length as the speed it adds at the centre. The solve keeps the push but sends the air round in a loop, so a jet
	 * also pulls air in behind it. A source point needs at least one of Force, Outflow and Swirl.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sources", meta=(PCG_Overridable))
	FName ForceAttribute = TEXT("FlowForce");

	/** The axes Force Attribute is in: World, or each source point's own rotation (turn the point to aim it). */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sources", meta=(PCG_Overridable))
	EPCGUtilsExAirFlowSourceSpace ForceSpace = EPCGUtilsExAirFlowSourceSpace::World;

	/**
	 * Sources pin. Optional point attribute (Double): air made (positive, a vent) or taken away (negative, suction)
	 * at the source, as the outward speed the air would have at the Radius with nothing in the way. Unlike Force this
	 * is fed into the solve itself, so the air really leaves (or arrives) through the open edges of the air box.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sources", meta=(PCG_Overridable))
	FName OutflowAttribute = TEXT("FlowOutflow");

	/**
	 * Sources pin. Optional point attribute (Double): swirl speed about the source point's up axis (its local Z), turning
	 * counter-clockwise seen from above for positive values. Tilt the point to tilt the vortex.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sources", meta=(PCG_Overridable))
	FName SwirlAttribute = TEXT("FlowSwirl");

	/**
	 * On (default): a source's Radius is its point's largest scaled half-size (the box you see). Off: Radius
	 * Attribute is read instead.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sources", meta=(PCG_Overridable))
	bool bRadiusFromBounds = true;

	/** Sources pin, Radius From Bounds off only. Point attribute (Double, greater than 0): how far each source reaches. Required then. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sources", meta=(PCG_Overridable, EditCondition="!bRadiusFromBounds"))
	FName RadiusAttribute = TEXT("FlowRadius");

	/** How each source fades from its centre to its Radius. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sources", meta=(PCG_Overridable))
	EPCGUtilsExAirFlowFalloff SourceFalloff = EPCGUtilsExAirFlowFalloff::Smooth;

	/** Multiplies every source's Force, Outflow and Swirl. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Sources", meta=(PCG_Overridable))
	double SourceStrength = 1.0;

	// ---- Air ----

	/**
	 * How many voxels wide an air cell is along each axis (1 to 16). Larger is coarser and much cheaper: memory and
	 * time fall with the cube of this.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Air", meta=(PCG_Overridable, ClampMin="1", ClampMax="16"))
	int32 AirCellVoxels = 1;

	/**
	 * Air Cell Voxels above 1 only. An air cell is solid when more than this fraction of its voxels are filled. 0
	 * (default): any filled voxel makes it solid, so thin walls still block the wind.
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Air", meta=(PCG_Overridable, ClampMin="0", ClampMax="0.999"))
	double SolidFraction = 0.0;

	/** How many air cells of air surround the set's bounds on each side. Past them the air is free, and the tensor gives no sample. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Air", meta=(PCG_Overridable, ClampMin="0"))
	int32 Padding = 4;

	/**
	 * On: the air stops at the bottom of the lowest cells and that floor is a wall, so wind cannot pass under the set
	 * (terrain, anything standing on the ground). Off (default): air all round (floating shapes).
	 */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Air", meta=(PCG_Overridable))
	bool bGroundAtBottom = false;

	/** The most air cells one set may use. Each costs about 60 bytes while solving and about 17 bytes kept in the tensor. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Air", meta=(PCG_Overridable, ClampMin="1"))
	int32 MaxAirCells = 4000000;

	// ---- Solve ----

	/** Blur passes over the starting wind (shadows and turbulence), before the solve. Softens shadow edges. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Solve", meta=(PCG_Overridable, ClampMin="0"))
	int32 SmoothPasses = 2;

	/** Most solver steps. More gets closer to the exact flow on large sets; the solve stops early once Tolerance is met. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Solve", meta=(PCG_Overridable, ClampMin="0"))
	int32 MaxIterations = 300;

	/** The solve stops when the leftover error falls below this fraction of where it started. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Settings|Solve", meta=(PCG_Overridable, ClampMin="0"))
	double Tolerance = 0.001;

	/** Copies the settings above into a tensor config. */
	FPCGUtilsExTensorVoxelAirFlowConfig MakeConfig() const;

	/**
	 * Checks the settings, each condition on its own. Returns false with one message naming the setting, its value and
	 * the constraint it breaks.
	 */
	static bool ValidateConfig(const FPCGUtilsExTensorVoxelAirFlowConfig& InConfig, FText& OutError);

	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual UPCGExFactoryData* CreateFactory(FPCGExContext* InContext, UPCGExFactoryData* InFactory) const override;
};
