// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGVoxelCellProperties.h"

#include "PCGUtilsExVoxelAirFlowSolver.generated.h"

struct FPCGVoxelGrid;

/** How a flow source's effect fades from its centre to its Radius. */
UENUM(BlueprintType)
enum class EPCGUtilsExAirFlowFalloff : uint8
{
	/** Full at the centre, easing to 0 at the Radius with no hard edge: (1 - (d/r)^2)^2. */
	Smooth,
	/** Straight line from full at the centre to 0 at the Radius. */
	Linear,
	/** Full everywhere inside the Radius, nothing outside. */
	Constant,
};

/** The axes a flow source's Force is given in. */
UENUM(BlueprintType)
enum class EPCGUtilsExAirFlowSourceSpace : uint8
{
	/** World axes: every source pushes along its Force as written. */
	World,
	/** The source point's own axes: Force (1, 0, 0) pushes along the point's forward, so turning the point aims it. */
	Point,
};

/** How a probe reads the solved air cells. */
UENUM(BlueprintType)
enum class EPCGUtilsExAirFlowSampling : uint8
{
	/** The flow of the air cell the probe is in. Steps from cell to cell. */
	Nearest,
	/**
	 * Blends the flow of the eight air cells around the probe by distance. Cells that are solid, sealed or past Max
	 * Distance are left out of the blend (the rest are reweighted), so no flow leaks out of a wall.
	 */
	Trilinear,
};

/**
 * The air flow solver of the old Voxel | Air Flow node, moved here unchanged when the node became the
 * Tensor : Voxel Air Flow tensor (2026-12-03). Wind past a voxel set: potential flow on a box of air cells with
 * wind shadows, optional turbulence and point sources, solved by preconditioned conjugate gradient.
 */
namespace PCGUtilsExVoxelAirFlow
{
	enum EAirState : uint8 { Moving = 0, Solid = 1, Sealed = 2 };

	/** One flow source, in world space. Force is already in world axes (Point space applied) and scaled by Source Strength. */
	struct FSource
	{
		FVector Position = FVector::ZeroVector;
		FVector Force = FVector::ZeroVector;
		FVector Axis = FVector::UpVector;
		double Outflow = 0.0;
		double Swirl = 0.0;
		double Radius = 1.0;
	};

	/** Everything the solve reads besides the grid and the sources. Already validated by the caller. */
	struct FSolveParams
	{
		/** The far wind, in WindSpace axes, its length the speed. */
		FVector Wind = FVector(500.0, 0.0, 0.0);
		EPCGVoxelDirectionSpace WindSpace = EPCGVoxelDirectionSpace::World;
		double WakeLength = 6.0;
		double WakeStrength = 0.8;
		double TurbulenceStrength = 0.0;
		double TurbulenceSize = 800.0;
		EPCGUtilsExAirFlowFalloff SourceFalloff = EPCGUtilsExAirFlowFalloff::Smooth;
		int32 AirCellVoxels = 1;
		double SolidFraction = 0.0;
		int32 Padding = 4;
		bool bGroundAtBottom = false;
		int32 MaxAirCells = 4000000;
		int32 SmoothPasses = 2;
		int32 MaxIterations = 300;
		double Tolerance = 0.001;
		/** Fill FFlowField::Distance (steps to the nearest solid air cell). */
		bool bComputeDistance = false;
		/** Seeds the turbulence. */
		int32 Seed = 0;
		/** Only seeds the turbulence too (each set of one node gets its own swirls), as the old node did. */
		int32 InputIndex = 0;
	};

	/**
	 * The solved air around one voxel set. Immutable once Solve returns; sampling is thread safe.
	 * Air cell c (absolute air-cell index) covers voxels c * AirCellVoxels .. c * AirCellVoxels + AirCellVoxels - 1.
	 */
	struct PCGUTILSPCGEXDYNMESHINTEROP_API FFlowField
	{
		FTransform GridToWorld = FTransform::Identity;
		FVector VoxelSize = FVector(100.0);
		int32 AirCellVoxels = 1;
		FVector AirSize = FVector(100.0);

		/** Absolute air-cell index of local (0, 0, 0), and the box size in air cells. */
		FIntVector Origin = FIntVector::ZeroValue;
		FIntVector Dims = FIntVector::ZeroValue;
		bool bGround = false;

		/** Per air cell (local index): EAirState. */
		TArray<uint8> State;
		/** Per air cell: the solved flow in grid axes, in the wind's unit. Zero in solid and sealed cells. */
		TArray<FVector3f> Velocity;
		/** Per air cell: how deep in a wind shadow it is (0 open, 1 right behind a solid or sealed in). */
		TArray<float> Shelter;
		/** Per air cell: face steps to the nearest solid cell (0 solid, 1 touching). Empty unless asked for. */
		TArray<int32> Distance;

		/** Solver steps taken, error left as a fraction of the start, and whether that met Tolerance. */
		int32 Iterations = 0;
		double ErrorRatio = 0.0;
		bool bConverged = true;
		int32 NumMoving = 0;

		int32 Num() const { return Dims.X * Dims.Y * Dims.Z; }
		bool Inside(const FIntVector& L) const
		{
			return static_cast<uint32>(L.X) < static_cast<uint32>(Dims.X) && static_cast<uint32>(L.Y) < static_cast<uint32>(Dims.Y)
				&& static_cast<uint32>(L.Z) < static_cast<uint32>(Dims.Z);
		}
		int32 Index(const FIntVector& L) const { return L.X + Dims.X * (L.Y + Dims.Y * L.Z); }

		/** Local index of the absolute air cell, or INDEX_NONE when it is outside the air box. */
		int32 FindCell(const FIntVector& AbsoluteCell) const
		{
			const FIntVector L = AbsoluteCell - Origin;
			return Inside(L) ? Index(L) : INDEX_NONE;
		}

		/** Continuous absolute air-cell coordinates of a world position (an air cell's centre lands on whole numbers). */
		FVector WorldToAirCells(const FVector& WorldPosition) const;

		/** World-space centre of an absolute air cell. */
		FVector AirCellCenterWorld(const FIntVector& AbsoluteCell) const;

		/** The solved flow of one air cell (local index), in world axes. */
		FVector CellFlowWorld(int32 LocalIndex) const;

		/**
		 * The flow at a world position, in world axes. False (no flow) when the position is outside the air box, its
		 * air cell is solid or sealed, or (MaxDistance above 0) that cell is more than MaxDistance face steps from a
		 * solid. Trilinear blends the usable cells of the eight around the position.
		 */
		bool SampleWorld(const FVector& WorldPosition, EPCGUtilsExAirFlowSampling Mode, int32 MaxDistance, FVector& OutFlow) const;

	private:
		bool IsUsable(int32 LocalIndex, int32 MaxDistance) const
		{
			return State[LocalIndex] == Moving && (MaxDistance <= 0 || Distance.IsEmpty() || Distance[LocalIndex] <= MaxDistance);
		}
	};

	/**
	 * Solves the air around Grid. Returns false with the reason in OutError when the set cannot be solved (zero wind
	 * with no sources; an air box larger than MaxAirCells). bHasSourceData says whether the Sources pin had data at
	 * all (zero wind is allowed then, even when every source turned out to have no effect).
	 */
	PCGUTILSPCGEXDYNMESHINTEROP_API bool Solve(const FPCGVoxelGrid& Grid, TConstArrayView<FSource> Sources, bool bHasSourceData,
		const FSolveParams& Params, FFlowField& OutField, FText& OutError);
}
