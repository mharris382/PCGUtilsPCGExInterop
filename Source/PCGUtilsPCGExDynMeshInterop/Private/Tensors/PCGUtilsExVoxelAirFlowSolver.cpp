// Copyright Max Harris
//
// Moved from PCGUtils (PCGUtilsVoxel/Private/Elements/PCGVoxelAirFlow.cpp) on 2026-12-03 when Voxel | Air Flow became
// the Tensor : Voxel Air Flow tensor. The solve is the old node's, step for step; only its outputs changed (an
// immutable field to sample instead of point data).

#include "Tensors/PCGUtilsExVoxelAirFlowSolver.h"

#include "Async/ParallelFor.h"
#include "Helpers/PCGHelpers.h"
#include "PCGModule.h"
#include "Voxel/PCGVoxelGrid.h"

#define LOCTEXT_NAMESPACE "PCGUtilsExVoxelAirFlowSolver"

namespace PCGUtilsExVoxelAirFlowSolverPrivate
{
	using PCGUtilsExVoxelAirFlow::EAirState;

	int32 AirFlowFloorDiv(int32 A, int32 B)
	{
		const int32 Q = A / B;
		return (A % B != 0 && (A < 0) != (B < 0)) ? Q - 1 : Q;
	}

	FIntVector AirFlowFloorDiv(const FIntVector& A, int32 B)
	{
		return FIntVector(AirFlowFloorDiv(A.X, B), AirFlowFloorDiv(A.Y, B), AirFlowFloorDiv(A.Z, B));
	}

	const FIntVector AirFlowUnit[3] = { FIntVector(1, 0, 0), FIntVector(0, 1, 0), FIntVector(0, 0, 1) };

	/** Sum of Fn(Index) over [0, Num), in parallel, added up in a fixed order so the result does not depend on threads. */
	template <typename TFn>
	double AirFlowParallelSum(int32 Num, TFn&& Fn)
	{
		constexpr int32 Chunk = 8192;
		const int32 NumChunks = (Num + Chunk - 1) / Chunk;
		TArray<double> Parts;
		Parts.SetNumZeroed(NumChunks);
		ParallelFor(NumChunks, [&](int32 C)
		{
			double Sum = 0.0;
			const int32 End = FMath::Min(Num, (C + 1) * Chunk);
			for (int32 Index = C * Chunk; Index < End; ++Index)
			{
				Sum += Fn(Index);
			}
			Parts[C] = Sum;
		});
		double Total = 0.0;
		for (const double Part : Parts)
		{
			Total += Part;
		}
		return Total;
	}

	/** The air around one voxel set: a box of air cells, in air-cell index space. */
	struct FAirBox
	{
		FIntVector Origin = FIntVector::ZeroValue; // absolute air-cell index of local (0, 0, 0)
		FIntVector Dims = FIntVector::ZeroValue;
		bool bGround = false;

		int32 Num() const { return Dims.X * Dims.Y * Dims.Z; }
		bool Inside(const FIntVector& L) const
		{
			return static_cast<uint32>(L.X) < static_cast<uint32>(Dims.X) && static_cast<uint32>(L.Y) < static_cast<uint32>(Dims.Y)
				&& static_cast<uint32>(L.Z) < static_cast<uint32>(Dims.Z);
		}
		int32 Index(const FIntVector& L) const { return L.X + Dims.X * (L.Y + Dims.Y * L.Z); }
		FIntVector Local(int32 Index) const
		{
			return FIntVector(Index % Dims.X, (Index / Dims.X) % Dims.Y, Index / (Dims.X * Dims.Y));
		}
		FIntVector FaceDims(int32 Axis) const { return Dims + AirFlowUnit[Axis]; }
		int32 FaceIndex(int32 Axis, const FIntVector& F) const
		{
			const FIntVector D = FaceDims(Axis);
			return F.X + D.X * (F.Y + D.Y * F.Z);
		}
		/** Whether the face on the -Axis or +Axis side of a cell, leaving the box, is the floor wall. */
		bool IsFloor(int32 Axis, int32 Sign) const { return bGround && Axis == 2 && Sign < 0; }
	};

	double AirFlowFalloff(EPCGUtilsExAirFlowFalloff Mode, double T)
	{
		switch (Mode)
		{
		case EPCGUtilsExAirFlowFalloff::Linear: return 1.0 - T;
		case EPCGUtilsExAirFlowFalloff::Constant: return 1.0;
		default: { const double U = 1.0 - T * T; return U * U; }
		}
	}

	/** Curl of a three-channel Perlin field at Q (noise space): swirls with no sources or sinks. */
	FVector AirFlowCurlNoise(const FVector& Q, const FVector Offsets[3])
	{
		constexpr double Eps = 0.05;
		auto Psi = [&](const FVector& P)
		{
			return FVector(FMath::PerlinNoise3D(P + Offsets[0]), FMath::PerlinNoise3D(P + Offsets[1]), FMath::PerlinNoise3D(P + Offsets[2]));
		};
		const FVector Dx = (Psi(Q + FVector(Eps, 0, 0)) - Psi(Q - FVector(Eps, 0, 0))) / (2.0 * Eps);
		const FVector Dy = (Psi(Q + FVector(0, Eps, 0)) - Psi(Q - FVector(0, Eps, 0))) / (2.0 * Eps);
		const FVector Dz = (Psi(Q + FVector(0, 0, Eps)) - Psi(Q - FVector(0, 0, Eps))) / (2.0 * Eps);
		return FVector(Dy.Z - Dz.Y, Dz.X - Dx.Z, Dx.Y - Dy.X);
	}
}

namespace PCGUtilsExVoxelAirFlow
{
	FVector FFlowField::WorldToAirCells(const FVector& WorldPosition) const
	{
		const FVector Half((AirCellVoxels - 1) * 0.5);
		return (GridToWorld.InverseTransformPositionNoScale(WorldPosition) / VoxelSize - Half) / AirCellVoxels;
	}

	FVector FFlowField::AirCellCenterWorld(const FIntVector& AbsoluteCell) const
	{
		const FVector Half((AirCellVoxels - 1) * 0.5);
		return GridToWorld.TransformPositionNoScale((FVector(AbsoluteCell) * AirCellVoxels + Half) * VoxelSize);
	}

	FVector FFlowField::CellFlowWorld(int32 LocalIndex) const
	{
		return GridToWorld.GetRotation().RotateVector(FVector(Velocity[LocalIndex]));
	}

	bool FFlowField::SampleWorld(const FVector& WorldPosition, EPCGUtilsExAirFlowSampling Mode, int32 MaxDistance, FVector& OutFlow) const
	{
		OutFlow = FVector::ZeroVector;
		if (State.IsEmpty())
		{
			return false;
		}
		const FVector C = WorldToAirCells(WorldPosition);
		if (C.ContainsNaN())
		{
			return false;
		}
		// The probe's own cell decides whether there is any flow, in both modes.
		const FIntVector Nearest = FIntVector(FMath::RoundToInt32(C.X), FMath::RoundToInt32(C.Y), FMath::RoundToInt32(C.Z)) - Origin;
		if (!Inside(Nearest) || !IsUsable(Index(Nearest), MaxDistance))
		{
			return false;
		}
		if (Mode == EPCGUtilsExAirFlowSampling::Nearest)
		{
			OutFlow = CellFlowWorld(Index(Nearest));
			return true;
		}

		const FVector Floor(FMath::FloorToDouble(C.X), FMath::FloorToDouble(C.Y), FMath::FloorToDouble(C.Z));
		const FVector T = C - Floor;
		const FIntVector Base = FIntVector(static_cast<int32>(Floor.X), static_cast<int32>(Floor.Y), static_cast<int32>(Floor.Z)) - Origin;
		FVector Sum = FVector::ZeroVector;
		double WeightSum = 0.0;
		for (int32 Corner = 0; Corner < 8; ++Corner)
		{
			const FIntVector Offset(Corner & 1, (Corner >> 1) & 1, (Corner >> 2) & 1);
			const FIntVector L = Base + Offset;
			if (!Inside(L) || !IsUsable(Index(L), MaxDistance))
			{
				continue;
			}
			const double W = (Offset.X ? T.X : 1.0 - T.X) * (Offset.Y ? T.Y : 1.0 - T.Y) * (Offset.Z ? T.Z : 1.0 - T.Z);
			Sum += FVector(Velocity[Index(L)]) * W;
			WeightSum += W;
		}
		// The nearest corner is usable and weighs at least 1/8, so WeightSum is never 0 here.
		OutFlow = GridToWorld.GetRotation().RotateVector(WeightSum > 0.0 ? Sum / WeightSum : FVector::ZeroVector);
		return true;
	}

	bool Solve(const FPCGVoxelGrid& Grid, TConstArrayView<FSource> Sources, bool bHasSourceData, const FSolveParams& Settings,
		FFlowField& OutField, FText& OutError)
	{
		using namespace PCGUtilsExVoxelAirFlowSolverPrivate;
		TRACE_CPUPROFILER_EVENT_SCOPE(PCGUtilsExVoxelAirFlow::Solve);

		double StrongestSource = 0.0;
		for (const FSource& Source : Sources)
		{
			StrongestSource = FMath::Max(StrongestSource, FMath::Max3(Source.Force.Size(), FMath::Abs(Source.Outflow), FMath::Abs(Source.Swirl)));
		}
		const int32 F = Settings.AirCellVoxels;

		// ---- Wind ----
		const FVector WindValue = Settings.Wind;
		if (WindValue.IsNearlyZero() && !bHasSourceData)
		{
			OutError = FText::Format(LOCTEXT("ZeroWind", "Wind is {0}; it must not be zero (its direction is the wind direction and its length the speed) unless the Sources pin has data."),
				FText::FromString(WindValue.ToString()));
			return false;
		}
		const FTransform& G = Grid.GridToWorld;
		const FVector WindGrid = Settings.WindSpace == EPCGVoxelDirectionSpace::World ? G.InverseTransformVectorNoScale(WindValue) : WindValue;
		const double WindSpeed = WindValue.IsNearlyZero() ? 0.0 : WindGrid.Size();
		const FVector WindDir = WindSpeed > 0.0 ? WindGrid / WindSpeed : FVector::ZeroVector;
		// What exposure 1 means: the wind speed, or the strongest source when sources alone drive the air.
		const double ReferenceSpeed = WindSpeed > 0.0 ? WindSpeed : (StrongestSource > 0.0 ? StrongestSource : 1.0);
		const FVector AirSize = Grid.VoxelSize * F;

		// ---- The air box ----
		FAirBox Air;
		Air.bGround = Settings.bGroundAtBottom;
		const FIntVector LowCell = AirFlowFloorDiv(Grid.MinCell, F);
		const FIntVector HighCell = AirFlowFloorDiv(Grid.MaxCell, F);
		Air.Origin = LowCell - FIntVector(Settings.Padding);
		if (Air.bGround)
		{
			Air.Origin.Z = LowCell.Z;
		}
		const FIntVector High = HighCell + FIntVector(Settings.Padding);
		const FIntVector Dims = High - Air.Origin + FIntVector(1);
		const int64 NumAir64 = static_cast<int64>(Dims.X) * Dims.Y * Dims.Z;
		if (NumAir64 > Settings.MaxAirCells)
		{
			OutError = FText::Format(LOCTEXT("TooMuchAir",
				"the air box is {0} x {1} x {2} = {3} air cells, more than Max Air Cells ({4}). Raise Air Cell Voxels, lower Padding, or raise Max Air Cells."),
				FText::AsNumber(Dims.X), FText::AsNumber(Dims.Y), FText::AsNumber(Dims.Z), FText::AsNumber(NumAir64),
				FText::AsNumber(Settings.MaxAirCells));
			return false;
		}
		Air.Dims = Dims;
		const int32 NumAir = Air.Num();

		// ---- Which air cells are solid ----
		TArray<uint8> State;
		State.SetNumZeroed(NumAir);
		{
			TArray<uint16> Filled;
			Filled.SetNumZeroed(NumAir);
			for (const FIntVector& Cell : Grid.Cells)
			{
				uint16& Count = Filled[Air.Index(AirFlowFloorDiv(Cell, F) - Air.Origin)];
				Count = static_cast<uint16>(FMath::Min<int32>(Count + 1, MAX_uint16));
			}
			const double Threshold = Settings.SolidFraction * F * F * F;
			for (int32 Index = 0; Index < NumAir; ++Index)
			{
				if (Filled[Index] > 0 && Filled[Index] > Threshold)
				{
					State[Index] = Solid;
				}
			}
		}

		// ---- Sealed air: not reachable from the open edge of the box ----
		{
			TArray<bool> Reached;
			Reached.SetNumZeroed(NumAir);
			TArray<int32> Queue;
			for (int32 Index = 0; Index < NumAir; ++Index)
			{
				if (State[Index] != Moving)
				{
					continue;
				}
				const FIntVector L = Air.Local(Index);
				const bool bEdge = L.X == 0 || L.X == Dims.X - 1 || L.Y == 0 || L.Y == Dims.Y - 1 || L.Z == Dims.Z - 1 || (L.Z == 0 && !Air.bGround);
				if (bEdge)
				{
					Reached[Index] = true;
					Queue.Add(Index);
				}
			}
			for (int32 Head = 0; Head < Queue.Num(); ++Head)
			{
				const FIntVector L = Air.Local(Queue[Head]);
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					for (int32 Sign = -1; Sign <= 1; Sign += 2)
					{
						const FIntVector N = L + AirFlowUnit[Axis] * Sign;
						if (!Air.Inside(N))
						{
							continue;
						}
						const int32 NI = Air.Index(N);
						if (State[NI] == Moving && !Reached[NI])
						{
							Reached[NI] = true;
							Queue.Add(NI);
						}
					}
				}
			}
			for (int32 Index = 0; Index < NumAir; ++Index)
			{
				if (State[Index] == Moving && !Reached[Index])
				{
					State[Index] = Sealed;
				}
			}
		}

		TArray<int32> Active;
		for (int32 Index = 0; Index < NumAir; ++Index)
		{
			if (State[Index] == Moving)
			{
				Active.Add(Index);
			}
		}
		const int32 NumActive = Active.Num();

		// ---- Distance to the solids (face steps), when asked for ----
		TArray<int32> Distance;
		if (Settings.bComputeDistance)
		{
			Distance.Init(MAX_int32, NumAir);
			TArray<int32> Queue;
			for (int32 Index = 0; Index < NumAir; ++Index)
			{
				if (State[Index] == Solid)
				{
					Distance[Index] = 0;
					Queue.Add(Index);
				}
			}
			for (int32 Head = 0; Head < Queue.Num(); ++Head)
			{
				const int32 From = Queue[Head];
				const FIntVector L = Air.Local(From);
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					for (int32 Sign = -1; Sign <= 1; Sign += 2)
					{
						const FIntVector N = L + AirFlowUnit[Axis] * Sign;
						if (Air.Inside(N) && Distance[Air.Index(N)] == MAX_int32)
						{
							Distance[Air.Index(N)] = Distance[From] + 1;
							Queue.Add(Air.Index(N));
						}
					}
				}
			}
		}

		// ---- Wind shadow: march upwind from each air cell to the first solid ----
		TArray<float> Shelter;
		Shelter.SetNumZeroed(NumAir);
		{
			FVector Step = -WindDir / AirSize; // in air cells
			if (WindSpeed > 0.0)
			{
				Step /= Step.GetAbsMax();      // one air cell along the main axis per step
			}
			const int32 Steps = WindSpeed > 0.0 ? FMath::CeilToInt32(Settings.WakeLength) : 0;
			const double Length = Settings.WakeLength;
			ParallelFor(NumAir, [&](int32 Index)
			{
				if (State[Index] == Sealed)
				{
					Shelter[Index] = 1.0f;
					return;
				}
				if (State[Index] != Moving || Steps == 0)
				{
					return;
				}
				const FVector From(Air.Local(Index));
				for (int32 S = 1; S <= Steps; ++S)
				{
					const FVector P = From + Step * S;
					const FIntVector N(FMath::RoundToInt32(P.X), FMath::RoundToInt32(P.Y), FMath::RoundToInt32(P.Z));
					if (!Air.Inside(N))
					{
						break;
					}
					if (State[Air.Index(N)] == Solid)
					{
						Shelter[Index] = static_cast<float>(FMath::Max(0.0, 1.0 - (S - 1) / Length));
						break;
					}
				}
			});
		}

		// ---- Starting wind per cell: free wind less the shadow, plus turbulence ----
		TArray<FVector3f> Velocity;
		Velocity.SetNumZeroed(NumAir);
		{
			FVector Offsets[3];
			FRandomStream Stream(PCGHelpers::ComputeSeed(Settings.Seed, Settings.InputIndex, 0xA1F));
			for (FVector& Offset : Offsets)
			{
				Offset = FVector(Stream.FRandRange(-1000.0, 1000.0), Stream.FRandRange(-1000.0, 1000.0), Stream.FRandRange(-1000.0, 1000.0));
			}
			const bool bTurbulence = Settings.TurbulenceStrength > 0.0;
			const double TurbulenceScale = Settings.TurbulenceStrength * ReferenceSpeed * 0.5;
			ParallelFor(NumActive, [&](int32 A)
			{
				const int32 Index = Active[A];
				FVector V = WindGrid * (1.0 - Settings.WakeStrength * Shelter[Index]);
				if (bTurbulence)
				{
					const FVector Position = FVector(Air.Local(Index) + Air.Origin) * AirSize;
					V += AirFlowCurlNoise(Position / Settings.TurbulenceSize, Offsets) * TurbulenceScale;
				}
				Velocity[Index] = FVector3f(V);
			});
		}

		// ---- Sources: pushes and swirls go into the starting air; outflow goes into the solve as made (or lost) air ----
		TArray<float> Made; // per air cell, in the solve's units (face speed summed over the cell's faces)
		if (!Sources.IsEmpty())
		{
			Made.SetNumZeroed(NumAir);
			const double FaceArea = FMath::Pow(AirSize.X * AirSize.Y * AirSize.Z, 2.0 / 3.0);
			const FVector Half((F - 1) * 0.5);
			auto CellCentre = [&](const FIntVector& L) { return (FVector(L + Air.Origin) * F + Half) * Grid.VoxelSize; };
			TArray<TPair<int32, double>> Touched;
			for (const FSource& Source : Sources)
			{
				const FVector Centre = G.InverseTransformPositionNoScale(Source.Position);
				const FVector Force = G.InverseTransformVectorNoScale(Source.Force);
				const FVector Axis = G.InverseTransformVectorNoScale(Source.Axis).GetSafeNormal(UE_SMALL_NUMBER, FVector::UpVector);
				const FVector CentreCells = (Centre / Grid.VoxelSize - Half) / F - FVector(Air.Origin);
				const FVector ReachCells = FVector(Source.Radius) / AirSize;
				const FIntVector Lo(
					FMath::Max(0, FMath::FloorToInt32(CentreCells.X - ReachCells.X)), FMath::Max(0, FMath::FloorToInt32(CentreCells.Y - ReachCells.Y)),
					FMath::Max(0, FMath::FloorToInt32(CentreCells.Z - ReachCells.Z)));
				const FIntVector Hi(
					FMath::Min(Dims.X - 1, FMath::CeilToInt32(CentreCells.X + ReachCells.X)), FMath::Min(Dims.Y - 1, FMath::CeilToInt32(CentreCells.Y + ReachCells.Y)),
					FMath::Min(Dims.Z - 1, FMath::CeilToInt32(CentreCells.Z + ReachCells.Z)));
				Touched.Reset();
				double TotalWeight = 0.0;
				for (int32 Z = Lo.Z; Z <= Hi.Z; ++Z)
				{
					for (int32 Y = Lo.Y; Y <= Hi.Y; ++Y)
					{
						for (int32 X = Lo.X; X <= Hi.X; ++X)
						{
							const FIntVector L(X, Y, Z);
							const int32 Index = Air.Index(L);
							if (State[Index] != Moving)
							{
								continue;
							}
							const FVector Offset = CellCentre(L) - Centre;
							const double T = Offset.Size() / Source.Radius;
							if (T >= 1.0)
							{
								continue;
							}
							const double Weight = AirFlowFalloff(Settings.SourceFalloff, T);
							FVector Add = Force * Weight;
							if (Source.Swirl != 0.0)
							{
								const FVector Across = Offset - Axis * (Offset | Axis);
								const double FromAxis = Across.Size();
								if (FromAxis > UE_KINDA_SMALL_NUMBER)
								{
									// Solid-body turning inside a small core, so the centre has no spike.
									const double Core = FMath::Min(1.0, FromAxis / (0.3 * Source.Radius));
									Add += (Axis ^ (Across / FromAxis)) * (Source.Swirl * Weight * Core);
								}
							}
							Velocity[Index] += FVector3f(Add);
							if (Source.Outflow != 0.0 && Weight > 0.0)
							{
								Touched.Emplace(Index, Weight);
								TotalWeight += Weight;
							}
						}
					}
				}
				if (Source.Outflow != 0.0)
				{
					// The air made per second, spread over the cells it reaches. A source smaller than a cell feeds the cell it is in.
					const double Total = Source.Outflow * 4.0 * UE_DOUBLE_PI * Source.Radius * Source.Radius / FaceArea;
					if (TotalWeight > 0.0)
					{
						for (const TPair<int32, double>& Cell : Touched)
						{
							Made[Cell.Key] += static_cast<float>(Total * Cell.Value / TotalWeight);
						}
					}
					else
					{
						const FIntVector Nearest(FMath::RoundToInt32(CentreCells.X), FMath::RoundToInt32(CentreCells.Y), FMath::RoundToInt32(CentreCells.Z));
						if (Air.Inside(Nearest) && State[Air.Index(Nearest)] == Moving)
						{
							Made[Air.Index(Nearest)] += static_cast<float>(Total);
						}
					}
				}
			}
		}

		// ---- Smoothing: 1-2-1 blur along each axis, over moving air only ----
		if (Settings.SmoothPasses > 0)
		{
			TArray<FVector3f> Temp;
			Temp.SetNumZeroed(NumAir);
			for (int32 Pass = 0; Pass < Settings.SmoothPasses; ++Pass)
			{
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					ParallelFor(NumActive, [&](int32 A)
					{
						const int32 Index = Active[A];
						const FIntVector L = Air.Local(Index);
						FVector3f Sum = Velocity[Index] * 2.0f;
						float Weight = 2.0f;
						for (int32 Sign = -1; Sign <= 1; Sign += 2)
						{
							const FIntVector N = L + AirFlowUnit[Axis] * Sign;
							if (Air.Inside(N) && State[Air.Index(N)] == Moving)
							{
								Sum += Velocity[Air.Index(N)];
								Weight += 1.0f;
							}
						}
						Temp[Index] = Sum / Weight;
					});
					for (const int32 Index : Active)
					{
						Velocity[Index] = Temp[Index];
					}
				}
			}
		}

		// ---- Face velocities (staggered grid). A face is open when every side of it in the box is moving air ----
		TArray<float> Faces[3];
		TArray<bool> FaceOpen[3];
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const FIntVector FD = Air.FaceDims(Axis);
			const int32 NumFaces = FD.X * FD.Y * FD.Z;
			Faces[Axis].SetNumZeroed(NumFaces);
			FaceOpen[Axis].SetNumZeroed(NumFaces);
			ParallelFor(NumFaces, [&](int32 FaceIndex)
			{
				const FIntVector Hi(FaceIndex % FD.X, (FaceIndex / FD.X) % FD.Y, FaceIndex / (FD.X * FD.Y));
				const FIntVector Lo = Hi - AirFlowUnit[Axis];
				const bool bInLo = Air.Inside(Lo), bInHi = Air.Inside(Hi);
				const bool bAirLo = bInLo && State[Air.Index(Lo)] == Moving;
				const bool bAirHi = bInHi && State[Air.Index(Hi)] == Moving;
				const bool bOpen = (bInLo ? bAirLo : !Air.IsFloor(Axis, -1)) && (bInHi ? bAirHi : true) && (bInLo || bInHi);
				if (!bOpen)
				{
					return;
				}
				FaceOpen[Axis][FaceIndex] = true;
				float Sum = 0.0f;
				int32 Count = 0;
				if (bAirLo) { Sum += Velocity[Air.Index(Lo)][Axis]; ++Count; }
				if (bAirHi) { Sum += Velocity[Air.Index(Hi)][Axis]; ++Count; }
				Faces[Axis][FaceIndex] = Count > 0 ? Sum / Count : 0.0f;
			});
		}

		// ---- Pressure solve: make the flow free of sources (conjugate gradient, Jacobi preconditioner) ----
		// For each moving air cell: sum over its open faces of (p - p_neighbour) = -divergence, with p = 0 outside the box.
		TArray<float> Pressure;
		Pressure.SetNumZeroed(NumAir);
		int32 Iteration = 0;
		double StartNorm = 0.0, Norm = 0.0, Target = 0.0;
		{
			TArray<uint8> Diagonal; // open faces per cell
			Diagonal.SetNumZeroed(NumAir);
			TArray<float> Residual, Direction, ADirection;
			Residual.SetNumZeroed(NumAir);
			Direction.SetNumZeroed(NumAir);
			ADirection.SetNumZeroed(NumAir);

			ParallelFor(NumActive, [&](int32 A)
			{
				const int32 Index = Active[A];
				const FIntVector L = Air.Local(Index);
				float Divergence = 0.0f;
				uint8 Open = 0;
				for (int32 Axis = 0; Axis < 3; ++Axis)
				{
					const int32 LoFace = Air.FaceIndex(Axis, L), HiFace = Air.FaceIndex(Axis, L + AirFlowUnit[Axis]);
					Divergence += Faces[Axis][HiFace] - Faces[Axis][LoFace];
					Open = static_cast<uint8>(Open + FaceOpen[Axis][LoFace] + FaceOpen[Axis][HiFace]);
				}
				Diagonal[Index] = Open;
				Residual[Index] = (Made.IsEmpty() ? 0.0f : Made[Index]) - Divergence;
			});

			auto ApplyA = [&](const TArray<float>& In, TArray<float>& Out)
			{
				ParallelFor(NumActive, [&](int32 A)
				{
					const int32 Index = Active[A];
					const FIntVector L = Air.Local(Index);
					float Sum = Diagonal[Index] * In[Index];
					for (int32 Axis = 0; Axis < 3; ++Axis)
					{
						for (int32 Sign = -1; Sign <= 1; Sign += 2)
						{
							const FIntVector N = L + AirFlowUnit[Axis] * Sign;
							if (Air.Inside(N) && FaceOpen[Axis][Air.FaceIndex(Axis, Sign > 0 ? N : L)])
							{
								Sum -= In[Air.Index(N)];
							}
						}
					}
					Out[Index] = Sum;
				});
			};

			// z = r / diag; d = z.
			ParallelFor(NumActive, [&](int32 A)
			{
				const int32 Index = Active[A];
				Direction[Index] = Diagonal[Index] > 0 ? Residual[Index] / Diagonal[Index] : 0.0f;
			});
			double RZ = AirFlowParallelSum(NumActive, [&](int32 A) { const int32 I = Active[A]; return double(Residual[I]) * Direction[I]; });
			StartNorm = FMath::Sqrt(AirFlowParallelSum(NumActive, [&](int32 A) { const double R = Residual[Active[A]]; return R * R; }));
			Target = StartNorm * Settings.Tolerance;
			Norm = StartNorm;
			for (; Iteration < Settings.MaxIterations && StartNorm > 0.0 && RZ > 0.0; ++Iteration)
			{
				ApplyA(Direction, ADirection);
				const double DAD = AirFlowParallelSum(NumActive, [&](int32 A) { const int32 I = Active[A]; return double(Direction[I]) * ADirection[I]; });
				if (!(DAD > 0.0))
				{
					break;
				}
				const float Alpha = static_cast<float>(RZ / DAD);
				ParallelFor(NumActive, [&](int32 A)
				{
					const int32 I = Active[A];
					Pressure[I] += Alpha * Direction[I];
					Residual[I] -= Alpha * ADirection[I];
				});
				Norm = FMath::Sqrt(AirFlowParallelSum(NumActive, [&](int32 A) { const double R = Residual[Active[A]]; return R * R; }));
				if (Norm <= Target)
				{
					++Iteration;
					break;
				}
				const double NewRZ = AirFlowParallelSum(NumActive, [&](int32 A)
				{
					const int32 I = Active[A];
					return Diagonal[I] > 0 ? double(Residual[I]) * Residual[I] / Diagonal[I] : 0.0;
				});
				const float Beta = static_cast<float>(NewRZ / RZ);
				RZ = NewRZ;
				ParallelFor(NumActive, [&](int32 A)
				{
					const int32 I = Active[A];
					const float Z = Diagonal[I] > 0 ? Residual[I] / Diagonal[I] : 0.0f;
					Direction[I] = Z + Beta * Direction[I];
				});
			}
			UE_LOG(LogPCG, Verbose, TEXT("Tensor : Voxel Air Flow: input %d: %d moving air cells, solve took %d steps, error %.2g of the start."),
				Settings.InputIndex, NumActive, Iteration, StartNorm > 0.0 ? Norm / StartNorm : 0.0);
		}

		// ---- Subtract the pressure gradient from open faces, then average faces back to cells ----
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			const FIntVector FD = Air.FaceDims(Axis);
			ParallelFor(Faces[Axis].Num(), [&](int32 FaceIndex)
			{
				if (!FaceOpen[Axis][FaceIndex])
				{
					return;
				}
				const FIntVector Hi(FaceIndex % FD.X, (FaceIndex / FD.X) % FD.Y, FaceIndex / (FD.X * FD.Y));
				const FIntVector Lo = Hi - AirFlowUnit[Axis];
				const float PLo = Air.Inside(Lo) ? Pressure[Air.Index(Lo)] : 0.0f;
				const float PHi = Air.Inside(Hi) ? Pressure[Air.Index(Hi)] : 0.0f;
				Faces[Axis][FaceIndex] -= PHi - PLo;
			});
		}
		ParallelFor(NumAir, [&](int32 Index)
		{
			if (State[Index] != Moving)
			{
				Velocity[Index] = FVector3f::ZeroVector;
				return;
			}
			const FIntVector L = Air.Local(Index);
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				Velocity[Index][Axis] = 0.5f * (Faces[Axis][Air.FaceIndex(Axis, L)] + Faces[Axis][Air.FaceIndex(Axis, L + AirFlowUnit[Axis])]);
			}
		});

		OutField = FFlowField();
		OutField.GridToWorld = FTransform(G.GetRotation(), G.GetLocation());
		OutField.VoxelSize = Grid.VoxelSize;
		OutField.AirCellVoxels = F;
		OutField.AirSize = AirSize;
		OutField.Origin = Air.Origin;
		OutField.Dims = Air.Dims;
		OutField.bGround = Air.bGround;
		OutField.State = MoveTemp(State);
		OutField.Velocity = MoveTemp(Velocity);
		OutField.Shelter = MoveTemp(Shelter);
		OutField.Distance = MoveTemp(Distance);
		OutField.Iterations = Iteration;
		OutField.ErrorRatio = StartNorm > 0.0 ? Norm / StartNorm : 0.0;
		OutField.bConverged = !(StartNorm > 0.0 && Norm > Target);
		OutField.NumMoving = NumActive;
		return true;
	}
}

#undef LOCTEXT_NAMESPACE
