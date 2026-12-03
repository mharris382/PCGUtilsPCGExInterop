// Copyright Max Harris
//
// Tensor : Voxel Air Flow. The solver tests are the old PCGUtils.Voxel.AirFlow.* tests on the same fixtures, now
// reading the solved field instead of Flow points (the Cells output and its exposure checks are gone with it). The
// Sampling and Node tests are new.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Containers/PCGExManagedObjects.h"
#include "Core/PCGExContext.h"
#include "Core/PCGExTensorSampler.h"
#include "Data/PCGPointArrayData.h"
#include "Metadata/PCGMetadata.h"
#include "Metadata/PCGMetadataDomain.h"
#include "PCGContext.h"
#include "Tensors/PCGUtilsExTensorVoxelAirFlow.h"
#include "UObject/UnrealType.h"

namespace PCGUtilsExTensorVoxelAirFlowTests
{
	constexpr EAutomationTestFlags AirFlowTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	/** Point data with one 100-unit point per cell. Voxel Size is set on the node (Constant) by MakeAirFlowSettings. */
	UPCGPointArrayData* MakeAirFlowVoxels(const TArray<FIntVector>& Cells)
	{
		UPCGPointArrayData* Points = NewObject<UPCGPointArrayData>();
		Points->SetNumPoints(Cells.Num());
		Points->AllocateProperties(EPCGPointNativeProperties::All);
		FPCGMetadataDomain* Elements = Points->Metadata->GetMetadataDomain(PCGMetadataDomainID::Elements);
		auto Transforms = Points->GetTransformValueRange();
		auto Mins = Points->GetBoundsMinValueRange();
		auto Maxs = Points->GetBoundsMaxValueRange();
		auto Keys = Points->GetMetadataEntryValueRange();
		for (int32 I = 0; I < Cells.Num(); ++I)
		{
			Transforms[I] = FTransform(FVector(Cells[I]) * 100.0);
			Mins[I] = -FVector(50.0);
			Maxs[I] = FVector(50.0);
			Keys[I] = Elements->AddEntry();
		}
		return Points;
	}

	TArray<FIntVector> AirFlowBlock(int32 X, int32 Y, int32 Z)
	{
		TArray<FIntVector> Cells;
		for (int32 K = 0; K < Z; ++K)
			for (int32 J = 0; J < Y; ++J)
				for (int32 I = 0; I < X; ++I)
					Cells.Add(FIntVector(I, J, K));
		return Cells;
	}

	/** Every cell of a hollow N^3 box (one cell thick). */
	TArray<FIntVector> AirFlowShell(int32 N)
	{
		TArray<FIntVector> Cells;
		for (const FIntVector& Cell : AirFlowBlock(N, N, N))
		{
			if (Cell.X == 0 || Cell.Y == 0 || Cell.Z == 0 || Cell.X == N - 1 || Cell.Y == N - 1 || Cell.Z == N - 1)
			{
				Cells.Add(Cell);
			}
		}
		return Cells;
	}

	/** Settings for exact, repeatable checks: no shadow, no blur, no turbulence, a tight solve (as the old tests). */
	UPCGUtilsExCreateTensorVoxelAirFlowSettings* MakeAirFlowSettings()
	{
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings = NewObject<UPCGUtilsExCreateTensorVoxelAirFlowSettings>();
		Settings->Grid.VoxelSize.Input = EPCGUtilsInputValueType::Constant;
		Settings->Grid.VoxelSize.Constant = FVector(100.0);
		Settings->Wind.Constant = FVector(100.0, 0.0, 0.0);
		Settings->WakeLength = 0.0;
		Settings->SmoothPasses = 0;
		Settings->MaxIterations = 2000;
		Settings->Tolerance = 1e-5;
		return Settings;
	}

	/** One cell at the origin with 8 air cells of padding: room for sources in free air at x = -400. */
	UPCGUtilsExCreateTensorVoxelAirFlowSettings* StillAirFlowSettings()
	{
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings = MakeAirFlowSettings();
		Settings->Wind.Constant = FVector::ZeroVector;
		Settings->Padding = 8;
		return Settings;
	}

	struct FAirFlowContextRelease
	{
		void operator()(FPCGContext* InContext) const { FPCGContext::Release(InContext); }
	};

	/** What running the node gave: its factory (null when the node failed early) and the preparation result. */
	struct FAirFlowRun
	{
		TUniquePtr<FPCGExContext, FAirFlowContextRelease> Context;
		UPCGUtilsExTensorVoxelAirFlowFactory* Factory = nullptr;
		PCGExFactories::EPreparationResult Result = PCGExFactories::EPreparationResult::None;

		bool Succeeded() const { return Factory && Result == PCGExFactories::EPreparationResult::Success && Factory->Snapshot.IsValid(); }
		const PCGUtilsExVoxelAirFlow::FFlowField* Field(int32 Index = 0) const
		{
			return Succeeded() && Factory->Snapshot->Fields.IsValidIndex(Index) ? &Factory->Snapshot->Fields[Index] : nullptr;
		}
	};

	/** Runs the node the way the PCGEx provider element does: CreateFactory, then Prepare (which solves). */
	FAirFlowRun RunAirFlow(UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings, const TArray<const UPCGData*>& VoxelSets, const UPCGData* SourceSet = nullptr)
	{
		FAirFlowRun Run;
		Run.Context.Reset(new FPCGExContext());
		Run.Context->InputData.TaggedData.Emplace_GetRef().Data = Settings;
		for (const UPCGData* Set : VoxelSets)
		{
			FPCGTaggedData& Tagged = Run.Context->InputData.TaggedData.Emplace_GetRef();
			Tagged.Data = Set;
			Tagged.Pin = PCGUtilsExTensorVoxelAirFlow::VoxelsPinLabel;
		}
		if (SourceSet)
		{
			FPCGTaggedData& Tagged = Run.Context->InputData.TaggedData.Emplace_GetRef();
			Tagged.Data = SourceSet;
			Tagged.Pin = PCGUtilsExTensorVoxelAirFlow::SourcesPinLabel;
		}
		Run.Factory = Cast<UPCGUtilsExTensorVoxelAirFlowFactory>(Settings->CreateFactory(Run.Context.Get(), nullptr));
		if (Run.Factory)
		{
			Run.Result = Run.Factory->Prepare(Run.Context.Get(), nullptr);
		}
		return Run;
	}

	FAirFlowRun RunAirFlow(UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings, const UPCGData* Set, const UPCGData* SourceSet = nullptr)
	{
		return RunAirFlow(Settings, TArray<const UPCGData*>{ Set }, SourceSet);
	}

	/** Flow at an absolute air cell, in world axes, or a NaN vector when the cell is outside the air box. */
	FVector AirFlowAt(const FAirFlowRun& Run, const FIntVector& Cell)
	{
		const PCGUtilsExVoxelAirFlow::FFlowField* Field = Run.Field();
		const int32 Index = Field ? Field->FindCell(Cell) : INDEX_NONE;
		return Index == INDEX_NONE ? FVector(NAN) : Field->CellFlowWorld(Index);
	}

	double AirShelterAt(const FAirFlowRun& Run, const FIntVector& Cell)
	{
		const PCGUtilsExVoxelAirFlow::FFlowField* Field = Run.Field();
		const int32 Index = Field ? Field->FindCell(Cell) : INDEX_NONE;
		return Index == INDEX_NONE ? -1.0 : Field->Shelter[Index];
	}

	int32 CountAirState(const PCGUtilsExVoxelAirFlow::FFlowField& Field, uint8 State)
	{
		int32 Count = 0;
		for (const uint8 S : Field.State)
		{
			Count += S == State ? 1 : 0;
		}
		return Count;
	}

	/** One flow source point: a box of half-size Radius at Location, turned by Rotation, with the given attributes (NAN = absent). */
	struct FAirFlowSourceSpec
	{
		FVector Location = FVector::ZeroVector;
		double Radius = 250.0;
		FRotator Rotation = FRotator::ZeroRotator;
		FVector Force = FVector(NAN);
		double Outflow = NAN;
		double Swirl = NAN;
	};

	UPCGPointArrayData* MakeAirFlowSources(const TArray<FAirFlowSourceSpec>& Specs)
	{
		UPCGPointArrayData* Points = NewObject<UPCGPointArrayData>();
		Points->SetNumPoints(Specs.Num());
		Points->AllocateProperties(EPCGPointNativeProperties::All);
		FPCGMetadataDomain* Elements = Points->Metadata->GetMetadataDomain(PCGMetadataDomainID::Elements);
		auto Transforms = Points->GetTransformValueRange();
		auto Mins = Points->GetBoundsMinValueRange();
		auto Maxs = Points->GetBoundsMaxValueRange();
		auto Keys = Points->GetMetadataEntryValueRange();
		for (int32 I = 0; I < Specs.Num(); ++I)
		{
			const FAirFlowSourceSpec& Spec = Specs[I];
			Transforms[I] = FTransform(Spec.Rotation, Spec.Location);
			Mins[I] = -FVector(Spec.Radius);
			Maxs[I] = FVector(Spec.Radius);
			Keys[I] = Elements->AddEntry();
			if (!Spec.Force.ContainsNaN())
			{
				Elements->FindOrCreateAttribute<FVector>(TEXT("FlowForce"), FVector::ZeroVector, false)->SetValue(Keys[I], Spec.Force);
			}
			if (!FMath::IsNaN(Spec.Outflow))
			{
				Elements->FindOrCreateAttribute<double>(TEXT("FlowOutflow"), 0.0, false)->SetValue(Keys[I], Spec.Outflow);
			}
			if (!FMath::IsNaN(Spec.Swirl))
			{
				Elements->FindOrCreateAttribute<double>(TEXT("FlowSwirl"), 0.0, false)->SetValue(Keys[I], Spec.Swirl);
			}
		}
		return Points;
	}

	/** The wall used by GoesAroundSolids and Sampling: x = 0, y and z from 0 to 4. */
	TArray<FIntVector> AirFlowWall()
	{
		TArray<FIntVector> Wall;
		for (int32 Z = 0; Z < 5; ++Z)
			for (int32 Y = 0; Y < 5; ++Y)
				Wall.Add(FIntVector(0, Y, Z));
		return Wall;
	}

	/** Samples the factory the way a PCGEx consumer does: through an operation it creates. */
	PCGExTensor::FTensorSample SampleAirFlow(const FAirFlowRun& Run, const FVector& Position)
	{
		const TSharedPtr<PCGExTensorOperation> Operation = Run.Factory ? Run.Factory->CreateOperation(Run.Context.Get()) : nullptr;
		return Operation ? Operation->Sample(0, FTransform(Position)) : PCGExTensor::FTensorSample();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsExVoxelAirFlowAroundTest,
	"PCGUtils.PCGExInterop.VoxelAirFlow.GoesAroundSolids", PCGUtilsExTensorVoxelAirFlowTests::AirFlowTestFlags)

bool FPCGUtilsExVoxelAirFlowAroundTest::RunTest(const FString&)
{
	using namespace PCGUtilsExTensorVoxelAirFlowTests;
	UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings = MakeAirFlowSettings();
	Settings->Padding = 6;
	const FAirFlowRun Run = RunAirFlow(Settings, MakeAirFlowVoxels(AirFlowWall()));
	const PCGUtilsExVoxelAirFlow::FFlowField* Field = Run.Field();
	UTEST_NOT_NULL(TEXT("The air was solved"), Field);
	TestTrue(*FString::Printf(TEXT("The air box is 13 x 17 x 17 air cells (%s)"), *Field->Dims.ToString()), Field->Dims == FIntVector(13, 17, 17));
	TestEqual(TEXT("The 25 wall cells are solid"), CountAirState(*Field, PCGUtilsExVoxelAirFlow::Solid), 25);
	TestTrue(TEXT("Air cells are voxel sized"), Field->AirSize.Equals(FVector(100.0)));

	const FVector Front = AirFlowAt(Run, FIntVector(-1, 2, 2));
	AddInfo(FString::Printf(TEXT("front %s"), *Front.ToString()));
	TestTrue(TEXT("In front of the wall the wind slows down (stagnation)"), Front.X > 0.0 && Front.X < 50.0);
	TestTrue(TEXT("In front of the wall's middle the flow does not lean sideways (symmetry)"), FMath::Abs(Front.Y) < 2.0 && FMath::Abs(Front.Z) < 2.0);

	const FVector Side = AirFlowAt(Run, FIntVector(0, -1, 2));
	const FVector Top = AirFlowAt(Run, FIntVector(0, 2, 5));
	AddInfo(FString::Printf(TEXT("side %s top %s"), *Side.ToString(), *Top.ToString()));
	TestTrue(TEXT("Beside the wall's edge the wind speeds up"), Side.Size() > 110.0);
	TestTrue(TEXT("Over the wall's top the wind speeds up"), Top.Size() > 110.0);
	TestTrue(TEXT("Beside the wall the flow bends outward (-Y)"), AirFlowAt(Run, FIntVector(-1, -1, 2)).Y < -5.0);

	const FVector Far = AirFlowAt(Run, FIntVector(-6, -6, -6));
	TestTrue(TEXT("Far from the wall the wind is about the free wind"), FMath::Abs(Far.X - 100.0) < 25.0);
	TestTrue(TEXT("Solid cells have no flow"), AirFlowAt(Run, FIntVector(0, 2, 2)).IsZero());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsExVoxelAirFlowShadowTest,
	"PCGUtils.PCGExInterop.VoxelAirFlow.ShadowsSealedAirAndFloor", PCGUtilsExTensorVoxelAirFlowTests::AirFlowTestFlags)

bool FPCGUtilsExVoxelAirFlowShadowTest::RunTest(const FString&)
{
	using namespace PCGUtilsExTensorVoxelAirFlowTests;
	const TArray<FIntVector> Cube = AirFlowBlock(3, 3, 3);
	{
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings = MakeAirFlowSettings();
		Settings->WakeLength = 6.0;
		Settings->WakeStrength = 0.8;
		const FAirFlowRun Run = RunAirFlow(Settings, MakeAirFlowVoxels(Cube));
		UTEST_NOT_NULL(TEXT("The air was solved"), Run.Field());
		TestEqual(TEXT("Right behind the cube: full shelter"), AirShelterAt(Run, FIntVector(3, 1, 1)), 1.0, 1e-6);
		TestEqual(TEXT("Three cells behind: shelter fades (1 - 2/6)"), AirShelterAt(Run, FIntVector(5, 1, 1)), 1.0 - 2.0 / 6.0, 1e-5);
		TestEqual(TEXT("In front of the cube: no shelter"), AirShelterAt(Run, FIntVector(-1, 1, 1)), 0.0, 1e-6);
		const double Behind = AirFlowAt(Run, FIntVector(4, 1, 1)).Size();
		AddInfo(FString::Printf(TEXT("speed behind %.2f"), Behind));
		TestTrue(TEXT("Behind the cube the wind is weak"), Behind < 60.0);
	}
	{
		// A hollow box: the air inside cannot be reached, so it is still and fully sheltered.
		const FAirFlowRun Run = RunAirFlow(MakeAirFlowSettings(), MakeAirFlowVoxels(AirFlowShell(5)));
		const PCGUtilsExVoxelAirFlow::FFlowField* Field = Run.Field();
		UTEST_NOT_NULL(TEXT("The air was solved"), Field);
		TestEqual(TEXT("The inside is sealed"), static_cast<int32>(Field->State[Field->FindCell(FIntVector(2, 2, 2))]), static_cast<int32>(PCGUtilsExVoxelAirFlow::Sealed));
		TestTrue(TEXT("Sealed air does not move"), AirFlowAt(Run, FIntVector(2, 2, 2)).IsNearlyZero());
		TestEqual(TEXT("Sealed air is fully sheltered"), AirShelterAt(Run, FIntVector(2, 2, 2)), 1.0);
		TestTrue(TEXT("Air outside the box moves"), AirFlowAt(Run, FIntVector(-2, 2, 2)).X > 10.0);
	}
	{
		// Standing on the ground: no air below the lowest cells, and air at the floor runs along it.
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings = MakeAirFlowSettings();
		Settings->bGroundAtBottom = true;
		const FAirFlowRun Run = RunAirFlow(Settings, MakeAirFlowVoxels(Cube));
		const PCGUtilsExVoxelAirFlow::FFlowField* Field = Run.Field();
		UTEST_NOT_NULL(TEXT("The air was solved"), Field);
		TestEqual(TEXT("No air below the floor"), Field->Origin.Z, 0);
		TestEqual(TEXT("Air cell count with the floor"), Field->Num(), 11 * 11 * 7);
		const FVector Floor = AirFlowAt(Run, FIntVector(-4, 1, 0));
		AddInfo(FString::Printf(TEXT("floor %s"), *Floor.ToString()));
		TestTrue(TEXT("Upwind at the floor the wind still blows"), Floor.X > 50.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsExVoxelAirFlowCoarseTest,
	"PCGUtils.PCGExInterop.VoxelAirFlow.CoarseCellsDistanceAndTurbulence", PCGUtilsExTensorVoxelAirFlowTests::AirFlowTestFlags)

bool FPCGUtilsExVoxelAirFlowCoarseTest::RunTest(const FString&)
{
	using namespace PCGUtilsExTensorVoxelAirFlowTests;
	const UPCGPointArrayData* Cube = MakeAirFlowVoxels(AirFlowBlock(4, 4, 4));
	{
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings = MakeAirFlowSettings();
		Settings->AirCellVoxels = 2;
		const FAirFlowRun Run = RunAirFlow(Settings, Cube);
		const PCGUtilsExVoxelAirFlow::FFlowField* Field = Run.Field();
		UTEST_NOT_NULL(TEXT("The coarse air was solved"), Field);
		TestTrue(TEXT("Air cells are two voxels wide"), Field->AirSize.Equals(FVector(200.0)));
		TestEqual(TEXT("Coarse air box"), Field->Num(), 10 * 10 * 10);
		TestEqual(TEXT("Coarse solid cells"), CountAirState(*Field, PCGUtilsExVoxelAirFlow::Solid), 8);
		UTEST_TRUE(TEXT("Air cell (-1, 0, 0) is there"), Field->FindCell(FIntVector(-1, 0, 0)) != INDEX_NONE);
		TestTrue(TEXT("It sits over voxels -2 and -1 (x = -150)"),
			Field->AirCellCenterWorld(FIntVector(-1, 0, 0)).Equals(FVector(-150.0, 50.0, 50.0), 1e-3));
	}
	{
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings = MakeAirFlowSettings();
		Settings->MaxDistance = 1;
		const FAirFlowRun Run = RunAirFlow(Settings, Cube);
		const PCGUtilsExVoxelAirFlow::FFlowField* Field = Run.Field();
		UTEST_NOT_NULL(TEXT("The air was solved"), Field);
		UTEST_EQUAL(TEXT("Max Distance on: distances were computed"), Field->Distance.Num(), Field->Num());
		int32 Touching = 0;
		for (int32 Index = 0; Index < Field->Num(); ++Index)
		{
			Touching += (Field->State[Index] != PCGUtilsExVoxelAirFlow::Solid && Field->Distance[Index] <= 1) ? 1 : 0;
		}
		TestEqual(TEXT("Air touching a face of the 4^3 cube"), Touching, 6 * 16);
		TestEqual(TEXT("Max Distance 1: a cell touching the cube gives a sample"), SampleAirFlow(Run, FVector(-100.0, 100.0, 100.0)).Effectors, 1);
		TestEqual(TEXT("Max Distance 1: a cell two steps away gives none"), SampleAirFlow(Run, FVector(-200.0, 100.0, 100.0)).Effectors, 0);
	}
	{
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Calm = MakeAirFlowSettings();
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Gusty = MakeAirFlowSettings();
		Gusty->TurbulenceStrength = 0.5;
		Gusty->TurbulenceSize = 300.0;
		const FAirFlowRun A = RunAirFlow(Calm, Cube);
		const FAirFlowRun B = RunAirFlow(Gusty, Cube);
		const FAirFlowRun C = RunAirFlow(Gusty, Cube);
		UTEST_TRUE(TEXT("All three solved"), A.Field() && B.Field() && C.Field());
		double Difference = 0.0;
		bool bFinite = true, bRepeatable = true;
		for (int32 Index = 0; Index < B.Field()->Num(); ++Index)
		{
			const FVector VA = A.Field()->CellFlowWorld(Index);
			const FVector VB = B.Field()->CellFlowWorld(Index);
			bFinite &= !VB.ContainsNaN();
			bRepeatable &= VB.Equals(C.Field()->CellFlowWorld(Index), 1e-4);
			Difference = FMath::Max(Difference, (VA - VB).Size());
		}
		TestTrue(TEXT("Turbulence changes the flow"), Difference > 5.0);
		TestTrue(TEXT("Turbulent flow has no NaN"), bFinite);
		TestTrue(TEXT("Same seed, same turbulence"), bRepeatable);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsExVoxelAirFlowErrorsTest,
	"PCGUtils.PCGExInterop.VoxelAirFlow.Errors", PCGUtilsExTensorVoxelAirFlowTests::AirFlowTestFlags)

bool FPCGUtilsExVoxelAirFlowErrorsTest::RunTest(const FString&)
{
	using namespace PCGUtilsExTensorVoxelAirFlowTests;
	const UPCGPointArrayData* Cube = MakeAirFlowVoxels(AirFlowBlock(2, 2, 2));
	{
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings = MakeAirFlowSettings();
		Settings->Wind.Constant = FVector::ZeroVector;
		AddExpectedError(TEXT("it must not be zero"), EAutomationExpectedErrorFlags::Contains, 1, false);
		TestFalse(TEXT("Zero wind gives no tensor"), RunAirFlow(Settings, Cube).Succeeded());
	}
	{
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings = MakeAirFlowSettings();
		Settings->MaxAirCells = 100;
		AddExpectedError(TEXT("the air box is 10 x 10 x 10 = 1,000 air cells, more than Max Air Cells (100)"), EAutomationExpectedErrorFlags::Contains, 1, false);
		TestFalse(TEXT("Too much air gives no tensor"), RunAirFlow(Settings, Cube).Succeeded());
	}
	{
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings = MakeAirFlowSettings();
		Settings->AirCellVoxels = 17;
		AddExpectedError(TEXT("Air Cell Voxels is 17; it must be from 1 to 16."), EAutomationExpectedErrorFlags::Contains, 1, false);
		const FAirFlowRun Run = RunAirFlow(Settings, Cube);
		TestNull(TEXT("A bad Air Cell Voxels stops the node before the solve"), Run.Factory);
	}
	{
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings = MakeAirFlowSettings();
		Settings->MaxDistance = -2;
		AddExpectedError(TEXT("Max Distance is -2; it must be 0 or greater."), EAutomationExpectedErrorFlags::Contains, 1, false);
		TestNull(TEXT("A negative Max Distance gives no tensor"), RunAirFlow(Settings, Cube).Factory);
	}
	{
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings = MakeAirFlowSettings();
		Settings->ForceAttribute = NAME_None;
		AddExpectedError(TEXT("Force Attribute is None; it must name the Sources point attribute (Vector)"), EAutomationExpectedErrorFlags::Contains, 1, false);
		TestNull(TEXT("An empty Force Attribute gives no tensor"), RunAirFlow(Settings, Cube).Factory);
	}
	{
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings = MakeAirFlowSettings();
		Settings->Wind.Input = EPCGUtilsInputValueType::Attribute;
		// Specific text: a bare "Wind" pattern would also swallow later messages that mention wind.
		AddExpectedError(TEXT("Wind (input 0): attribute 'Wind' was not found"), EAutomationExpectedErrorFlags::Contains, 1, false);
		TestFalse(TEXT("A missing @Data.Wind gives no tensor"), RunAirFlow(Settings, Cube).Succeeded());
	}
	{
		AddExpectedError(TEXT("the Voxels pin has no data"), EAutomationExpectedErrorFlags::Contains, 1, false);
		TestFalse(TEXT("No voxel set gives no tensor"), RunAirFlow(MakeAirFlowSettings(), TArray<const UPCGData*>()).Succeeded());
	}
	{
		// Not an error: too few solver steps still gives a tensor, with a warning naming the limit.
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings = MakeAirFlowSettings();
		Settings->MaxIterations = 1;
		AddExpectedMessagePlain(TEXT("the solve stopped at Max Iterations (1)"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		TestTrue(TEXT("An unfinished solve still gives a tensor"), RunAirFlow(Settings, Cube).Succeeded());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsExVoxelAirFlowSourcesTest,
	"PCGUtils.PCGExInterop.VoxelAirFlow.SourcesPushVentAndSwirl", PCGUtilsExTensorVoxelAirFlowTests::AirFlowTestFlags)

bool FPCGUtilsExVoxelAirFlowSourcesTest::RunTest(const FString&)
{
	using namespace PCGUtilsExTensorVoxelAirFlowTests;
	const UPCGPointArrayData* Cell = MakeAirFlowVoxels({ FIntVector(0, 0, 0) });
	{
		// A vent at x = -400 with no wind: air leaves it in every direction.
		FAirFlowSourceSpec Vent;
		Vent.Location = FVector(-400.0, 0.0, 0.0);
		Vent.Outflow = 100.0;
		const FAirFlowRun Run = RunAirFlow(StillAirFlowSettings(), Cell, MakeAirFlowSources({ Vent }));
		UTEST_NOT_NULL(TEXT("Sources alone give a flow (zero wind is allowed with sources)"), Run.Field());
		const FVector East = AirFlowAt(Run, FIntVector(-2, 0, 0)), West = AirFlowAt(Run, FIntVector(-6, 0, 0)), Up = AirFlowAt(Run, FIntVector(-4, 0, 2));
		AddInfo(FString::Printf(TEXT("vent east %s west %s up %s"), *East.ToString(), *West.ToString(), *Up.ToString()));
		TestTrue(TEXT("East of the vent the air flows east"), East.X > 10.0);
		TestTrue(TEXT("West of the vent the air flows west"), West.X < -10.0);
		TestTrue(TEXT("Above the vent the air rises"), Up.Z > 10.0);
		TestTrue(TEXT("Air slows with distance from the vent"), AirFlowAt(Run, FIntVector(-7, 0, 0)).Size() < West.Size());

		// The same source with negative outflow sucks air in.
		Vent.Outflow = -100.0;
		const FAirFlowRun Sink = RunAirFlow(StillAirFlowSettings(), Cell, MakeAirFlowSources({ Vent }));
		TestTrue(TEXT("East of a sink the air flows west, into it"), AirFlowAt(Sink, FIntVector(-2, 0, 0)).X < -10.0);
	}
	{
		// A vortex about +Z: counter-clockwise seen from above.
		FAirFlowSourceSpec Vortex;
		Vortex.Location = FVector(-400.0, 0.0, 0.0);
		Vortex.Radius = 300.0;
		Vortex.Swirl = 100.0;
		const FAirFlowRun Run = RunAirFlow(StillAirFlowSettings(), Cell, MakeAirFlowSources({ Vortex }));
		UTEST_NOT_NULL(TEXT("Swirl flow solved"), Run.Field());
		const FVector East = AirFlowAt(Run, FIntVector(-2, 0, 0)), North = AirFlowAt(Run, FIntVector(-4, 2, 0));
		AddInfo(FString::Printf(TEXT("swirl east %s north %s"), *East.ToString(), *North.ToString()));
		TestTrue(TEXT("East of the vortex the air goes north (+Y)"), East.Y > 10.0);
		TestTrue(TEXT("North of the vortex the air goes west (-X)"), North.X < -10.0);
		TestTrue(TEXT("A vortex about Z does not lift the air"), FMath::Abs(East.Z) < 1.0);
	}
	{
		// A fan pushing along world +Y, and a fan pushing along its own X turned a quarter about Z: both blow +Y.
		FAirFlowSourceSpec Fan;
		Fan.Location = FVector(-400.0, 0.0, 0.0);
		Fan.Force = FVector(0.0, 100.0, 0.0);
		const FAirFlowRun World = RunAirFlow(StillAirFlowSettings(), Cell, MakeAirFlowSources({ Fan }));
		const FVector AtWorldFan = AirFlowAt(World, FIntVector(-4, 0, 0));
		Fan.Force = FVector(100.0, 0.0, 0.0);
		Fan.Rotation = FRotator(0.0, 90.0, 0.0);
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* PointSpace = StillAirFlowSettings();
		PointSpace->ForceSpace = EPCGUtilsExAirFlowSourceSpace::Point;
		const FVector AtPointFan = AirFlowAt(RunAirFlow(PointSpace, Cell, MakeAirFlowSources({ Fan })), FIntVector(-4, 0, 0));
		AddInfo(FString::Printf(TEXT("fan world %s point %s"), *AtWorldFan.ToString(), *AtPointFan.ToString()));
		TestTrue(TEXT("A world fan blows along its Force"), AtWorldFan.Y > 20.0);
		TestTrue(TEXT("A Point-space fan blows along its turned forward"), AtPointFan.Y > 20.0 && FMath::Abs(AtPointFan.X) < 0.2 * AtPointFan.Y);
		TestTrue(TEXT("World and turned Point-space fans agree"), AtWorldFan.Equals(AtPointFan, 1.0));
	}
	{
		// Sources add to the wind.
		FAirFlowSourceSpec Vent;
		Vent.Location = FVector(-400.0, 0.0, 0.0);
		Vent.Outflow = 100.0;
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Windy = StillAirFlowSettings();
		Windy->Wind.Constant = FVector(100.0, 0.0, 0.0);
		const FAirFlowRun Run = RunAirFlow(Windy, Cell, MakeAirFlowSources({ Vent }));
		TestTrue(TEXT("Downwind of a vent the air is faster than the wind"), AirFlowAt(Run, FIntVector(-2, 0, 0)).X > 105.0);
		TestTrue(TEXT("Upwind of a vent the air is slower than the wind"), AirFlowAt(Run, FIntVector(-6, 0, 0)).X < 95.0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsExVoxelAirFlowSourceErrorsTest,
	"PCGUtils.PCGExInterop.VoxelAirFlow.SourceErrors", PCGUtilsExTensorVoxelAirFlowTests::AirFlowTestFlags)

bool FPCGUtilsExVoxelAirFlowSourceErrorsTest::RunTest(const FString&)
{
	using namespace PCGUtilsExTensorVoxelAirFlowTests;
	const UPCGPointArrayData* Cell = MakeAirFlowVoxels({ FIntVector(0, 0, 0) });
	{
		FAirFlowSourceSpec Bare;
		AddExpectedError(TEXT("Sources input 0: none of Force Attribute 'FlowForce', Outflow Attribute 'FlowOutflow' and Swirl Attribute 'FlowSwirl' exists on its points"),
			EAutomationExpectedErrorFlags::Contains, 1, false);
		TestFalse(TEXT("A source with no effect attribute gives no tensor"), RunAirFlow(StillAirFlowSettings(), Cell, MakeAirFlowSources({ Bare })).Succeeded());
	}
	{
		FAirFlowSourceSpec Flat;
		Flat.Radius = 0.0;
		Flat.Outflow = 10.0;
		AddExpectedError(TEXT("Sources input 0: point 0: its largest scaled half-size is 0"), EAutomationExpectedErrorFlags::Contains, 1, false);
		TestFalse(TEXT("A source with no bounds gives no tensor"), RunAirFlow(StillAirFlowSettings(), Cell, MakeAirFlowSources({ Flat })).Succeeded());
	}
	{
		FAirFlowSourceSpec Vent;
		Vent.Outflow = 10.0;
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings = StillAirFlowSettings();
		Settings->bRadiusFromBounds = false;
		AddExpectedError(TEXT("Radius Attribute 'FlowRadius' does not exist on the points."), EAutomationExpectedErrorFlags::Contains, 1, false);
		TestFalse(TEXT("A missing radius attribute gives no tensor"), RunAirFlow(Settings, Cell, MakeAirFlowSources({ Vent })).Succeeded());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsExVoxelAirFlowSamplingTest,
	"PCGUtils.PCGExInterop.VoxelAirFlow.Sampling", PCGUtilsExTensorVoxelAirFlowTests::AirFlowTestFlags)

bool FPCGUtilsExVoxelAirFlowSamplingTest::RunTest(const FString&)
{
	using namespace PCGUtilsExTensorVoxelAirFlowTests;
	UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings = MakeAirFlowSettings();
	Settings->Padding = 6;
	const UPCGPointArrayData* Wall = MakeAirFlowVoxels(AirFlowWall());
	const FAirFlowRun Run = RunAirFlow(Settings, Wall);
	UTEST_NOT_NULL(TEXT("The air was solved"), Run.Field());

	// Inside: the air cell's flow, one effector, the tensor weight.
	const PCGExTensor::FTensorSample Front = SampleAirFlow(Run, FVector(-100.0, 200.0, 200.0));
	TestEqual(TEXT("A probe in air has one effector"), Front.Effectors, 1);
	TestTrue(TEXT("Nearest: the sample is the air cell's flow"), Front.DirectionAndSize.Equals(AirFlowAt(Run, FIntVector(-1, 2, 2)), 1e-4));
	TestEqual(TEXT("Weight is Tensor Weight"), Front.Weight, 1.0);
	TestTrue(TEXT("Nearest: anywhere in the cell reads the same"), SampleAirFlow(Run, FVector(-140.0, 230.0, 170.0)).DirectionAndSize.Equals(Front.DirectionAndSize, 1e-4));

	// Outside, solid, sealed: no effect.
	TestEqual(TEXT("A probe outside the air box has no effect"), SampleAirFlow(Run, FVector(5000.0, 0.0, 0.0)).Effectors, 0);
	TestEqual(TEXT("A probe in a solid cell has no effect"), SampleAirFlow(Run, FVector(0.0, 200.0, 200.0)).Effectors, 0);
	TestTrue(TEXT("...and a zero vector"), SampleAirFlow(Run, FVector(0.0, 200.0, 200.0)).DirectionAndSize.IsZero());
	{
		const FAirFlowRun Shell = RunAirFlow(MakeAirFlowSettings(), MakeAirFlowVoxels(AirFlowShell(5)));
		TestEqual(TEXT("A probe in sealed air has no effect"), SampleAirFlow(Shell, FVector(200.0, 200.0, 200.0)).Effectors, 0);
	}

	// Trilinear: exact at a cell centre, a blend between two air cells, and no flow taken from a solid neighbour.
	{
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Trilinear = MakeAirFlowSettings();
		Trilinear->Padding = 6;
		Trilinear->Sampling = EPCGUtilsExAirFlowSampling::Trilinear;
		const FAirFlowRun Blend = RunAirFlow(Trilinear, Wall);
		UTEST_NOT_NULL(TEXT("The trilinear air was solved"), Blend.Field());
		TestTrue(TEXT("Trilinear at a cell centre is that cell"), SampleAirFlow(Blend, FVector(-300.0, 200.0, 200.0)).DirectionAndSize.Equals(AirFlowAt(Blend, FIntVector(-3, 2, 2)), 1e-3));
		const FVector Mid = (AirFlowAt(Blend, FIntVector(-3, 2, 2)) + AirFlowAt(Blend, FIntVector(-2, 2, 2))) * 0.5;
		TestTrue(TEXT("Trilinear halfway between two cells is their mean"), SampleAirFlow(Blend, FVector(-250.0, 200.0, 200.0)).DirectionAndSize.Equals(Mid, 1e-3));
		TestTrue(TEXT("Trilinear next to the wall leaves the solid cell out"), SampleAirFlow(Blend, FVector(-60.0, 200.0, 200.0)).DirectionAndSize.Equals(AirFlowAt(Blend, FIntVector(-1, 2, 2)), 1e-3));
	}

	// Potency scales; Normalize keeps only the direction.
	{
		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Strong = MakeAirFlowSettings();
		Strong->Padding = 6;
		Strong->Potency = 2.0;
		Strong->TensorWeight = 3.0;
		const FAirFlowRun Doubled = RunAirFlow(Strong, Wall);
		const PCGExTensor::FTensorSample Sample = SampleAirFlow(Doubled, FVector(-100.0, 200.0, 200.0));
		TestTrue(TEXT("Potency 2 doubles the flow"), Sample.DirectionAndSize.Equals(Front.DirectionAndSize * 2.0, 1e-3));
		TestEqual(TEXT("Tensor Weight 3 is the weight"), Sample.Weight, 3.0);

		UPCGUtilsExCreateTensorVoxelAirFlowSettings* Unit = MakeAirFlowSettings();
		Unit->Padding = 6;
		Unit->bNormalize = true;
		Unit->NormalizedLength = 1.0;
		const PCGExTensor::FTensorSample Normalized = SampleAirFlow(RunAirFlow(Unit, Wall), FVector(-100.0, 200.0, 200.0));
		TestEqual(TEXT("Normalize: length 1"), Normalized.DirectionAndSize.Size(), 1.0, 1e-6);
		TestTrue(TEXT("Normalize: same direction"), Normalized.DirectionAndSize.Equals(Front.DirectionAndSize.GetSafeNormal(), 1e-6));
	}

	// Two sets: where both sets' air reaches, the flows add up.
	{
		const FAirFlowRun Two = RunAirFlow(Settings, TArray<const UPCGData*>{ Wall, Wall });
		const PCGExTensor::FTensorSample Both = SampleAirFlow(Two, FVector(-100.0, 200.0, 200.0));
		TestEqual(TEXT("Two overlapping sets: two effectors"), Both.Effectors, 2);
		TestTrue(TEXT("Two overlapping sets: the flows add"), Both.DirectionAndSize.Equals(Front.DirectionAndSize * 2.0, 1e-3));
	}

	// Through the stock PCGEx sampler: inside succeeds, outside fails (so extrusion stops there).
	{
		TArray<TSharedPtr<PCGExTensorOperation>> Ops = { Run.Factory->CreateOperation(Run.Context.Get()) };
		UTEST_TRUE(TEXT("The operation was created"), Ops[0].IsValid());
		UPCGExTensorSampler* Sampler = NewObject<UPCGExTensorSampler>();
		bool bSuccess = false;
		Sampler->Sample(Ops, 0, FTransform(FVector(-300.0, 200.0, 200.0)), bSuccess);
		TestTrue(TEXT("The PCGEx sampler succeeds in the air"), bSuccess);
		Sampler->Sample(Ops, 0, FTransform(FVector(5000.0, 0.0, 0.0)), bSuccess);
		TestFalse(TEXT("The PCGEx sampler fails outside the air"), bSuccess);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsExVoxelAirFlowNodeTest,
	"PCGUtils.PCGExInterop.VoxelAirFlow.Node", PCGUtilsExTensorVoxelAirFlowTests::AirFlowTestFlags)

bool FPCGUtilsExVoxelAirFlowNodeTest::RunTest(const FString&)
{
	const UPCGUtilsExCreateTensorVoxelAirFlowSettings* Settings = GetDefault<UPCGUtilsExCreateTensorVoxelAirFlowSettings>();

	// Pin order: the data the tensor is made from, then the optional pins (Sources, then the base's Parent Tensor).
	const TArray<FPCGPinProperties> Pins = Settings->InputPinProperties();
	UTEST_EQUAL(TEXT("Three input pins"), Pins.Num(), 3);
	TestEqual(TEXT("Voxels is the first pin"), Pins[0].Label, PCGUtilsExTensorVoxelAirFlow::VoxelsPinLabel);
	TestTrue(TEXT("Voxels is required"), Pins[0].IsRequiredPin());
	TestEqual(TEXT("Sources is the second pin"), Pins[1].Label, PCGUtilsExTensorVoxelAirFlow::SourcesPinLabel);
	TestFalse(TEXT("Sources is optional"), Pins[1].IsRequiredPin());
	TestEqual(TEXT("Parent Tensor comes last"), Pins[2].Label, PCGExTensor::SourceTensorConfigSourceLabel);

#if WITH_EDITOR
	TestEqual(TEXT("Title follows the PCGEx tensor convention"), Settings->GetDefaultNodeTitle().ToString(), FString(TEXT("PCGEx | Tensor : Voxel Air Flow")));
#endif

#if WITH_EDITORONLY_DATA
	// Every attribute name the node reads is an editable FName setting with a tooltip.
	int32 NameSettings = 0;
	for (TFieldIterator<FNameProperty> It(UPCGUtilsExCreateTensorVoxelAirFlowSettings::StaticClass(), EFieldIteratorFlags::ExcludeSuper); It; ++It)
	{
		++NameSettings;
		TestTrue(*FString::Printf(TEXT("%s is editable"), *It->GetName()), It->HasAnyPropertyFlags(CPF_Edit));
		TestTrue(*FString::Printf(TEXT("%s has a tooltip"), *It->GetName()), !It->GetMetaData(TEXT("ToolTip")).IsEmpty());
	}
	TestEqual(TEXT("Force, Outflow, Swirl and Radius attribute settings"), NameSettings, 4);
#endif
	return true;
}

#endif
