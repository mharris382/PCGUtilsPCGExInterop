// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Async/ParallelFor.h"
#include "Core/PCGExTensorSampler.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Field/FieldSystemComponent.h"
#include "Field/FieldSystemNodes.h"
#include "Field/FieldSystemObjects.h"
#include "Fields/PCGUtilsPhysicsFieldSnapshot.h"
#include "GameFramework/Actor.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "PCGParamData.h"
#include "Metadata/PCGMetadata.h"
#include "Tensors/PCGExTensorConstant.h"
#include "Tensors/PCGUtilsExTensorPhysicsField.h"

#if WITH_EDITORONLY_DATA
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "Engine/Blueprint.h"
#endif

using namespace PCGUtilsPhysicsFields;

namespace PCGUtilsPhysicsFieldTests
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	FFieldSystemCommand UniformCommand(const EFieldPhysicsType Type, const FVector& Direction, const float Magnitude)
	{
		return FFieldSystemCommand(Type, new FUniformVector(Magnitude, Direction));
	}

	/** Radial vector from Center with Magnitude, culled to a sphere of Radius around Center. */
	FFieldSystemCommand BoundedRadialCommand(const FVector& Center, const float Radius, const float Magnitude)
	{
		FRadialFalloff* Sphere = new FRadialFalloff(1.f, 0.f, 1.f, 0.f, Radius, Center, EFieldFalloffType::Field_FallOff_None);
		FRadialVector* Radial = new FRadialVector(Magnitude, Center);
		return FFieldSystemCommand(EFieldPhysicsType::Field_LinearVelocity, new FCullingField<FVector>(Sphere, Radial, EFieldCullingOperationType::Field_Culling_Outside));
	}

	bool Add(FFieldSnapshot& Snapshot, const FFieldSystemCommand& Command)
	{
		FString Reason;
		return Snapshot.AddCommand(Command, TEXT("test"), ECommandOrigin::Synthetic, false, Reason);
	}

	struct FScopedWorld
	{
		UWorld* World = nullptr;

		explicit FScopedWorld(const EWorldType::Type Type)
		{
			World = UWorld::CreateWorld(Type, false);
			FWorldContext& Context = GEngine->CreateNewWorldContext(Type);
			Context.SetCurrentWorld(World);
		}

		~FScopedWorld()
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}
	};
}

using namespace PCGUtilsPhysicsFieldTests;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPhysicsFieldUniformTest, "PCGUtils.PCGExInterop.PhysicsField.Uniform", PCGUtilsPhysicsFieldTests::Flags)
bool FPCGUtilsPhysicsFieldUniformTest::RunTest(const FString&)
{
	FFieldSnapshot Snapshot(EFieldPhysicsType::Field_LinearVelocity);
	TestTrue(TEXT("A Linear Velocity vector command is accepted"), Add(Snapshot, UniformCommand(EFieldPhysicsType::Field_LinearVelocity, FVector(0, 0, 1), 500.f)));

	for (const FVector& P : {FVector::ZeroVector, FVector(1000, -2000, 50), FVector(-1e5, 3e4, -7)})
	{
		const FFieldSample S = Snapshot.Evaluate(P);
		TestEqual(TEXT("Uniform field: one contribution everywhere"), S.Contributions, 1);
		TestTrue(*FString::Printf(TEXT("Uniform field value at %s is (0,0,500), got %s"), *P.ToString(), *S.Sum.ToString()), S.Sum.Equals(FVector(0, 0, 500), 1e-3));
	}

	FPCGUtilsExTensorPhysicsFieldConfig Config;
	Config.MagnitudeScale = 0.01;
	Config.TensorWeight = 2.0;
	const PCGExTensor::FTensorSample T = PCGUtilsExTensorPhysicsField::MakeTensorSample(Snapshot.Evaluate(FVector::ZeroVector), Config, FTransform::Identity);
	TestTrue(TEXT("Magnitude Scale converts 500 to 5"), T.DirectionAndSize.Equals(FVector(0, 0, 5), 1e-6));
	TestEqual(TEXT("Effectors = contributing commands"), T.Effectors, 1);
	TestEqual(TEXT("Weight = Tensor Weight"), T.Weight, 2.0);
	TestTrue(TEXT("Rotation X axis follows the direction"), T.Rotation.GetAxisX().Equals(FVector(0, 0, 1), 1e-4));

	Config.bNormalize = true;
	Config.NormalizedLength = 3.0;
	const PCGExTensor::FTensorSample N = PCGUtilsExTensorPhysicsField::MakeTensorSample(Snapshot.Evaluate(FVector::ZeroVector), Config, FTransform::Identity);
	TestTrue(TEXT("Normalize replaces the length"), N.DirectionAndSize.Equals(FVector(0, 0, 3), 1e-6));

	Config.bNormalize = false;
	Config.Mutations.bInvert = true;
	const PCGExTensor::FTensorSample I = PCGUtilsExTensorPhysicsField::MakeTensorSample(Snapshot.Evaluate(FVector::ZeroVector), Config, FTransform::Identity);
	TestTrue(TEXT("Invert mutation is applied once"), I.DirectionAndSize.Equals(FVector(0, 0, -5), 1e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPhysicsFieldRadialTest, "PCGUtils.PCGExInterop.PhysicsField.RadialFalloff", PCGUtilsPhysicsFieldTests::Flags)
bool FPCGUtilsPhysicsFieldRadialTest::RunTest(const FString&)
{
	const FVector Center(1000, 500, 200); // translated source
	FFieldSnapshot Snapshot(EFieldPhysicsType::Field_LinearVelocity);
	TestTrue(TEXT("Bounded radial command accepted"), Add(Snapshot, BoundedRadialCommand(Center, 300.f, 50.f)));

	const FVector Inside = Center + FVector(0, 100, 0);
	const FFieldSample In = Snapshot.Evaluate(Inside);
	TestEqual(TEXT("Inside the sphere: one contribution"), In.Contributions, 1);
	TestTrue(*FString::Printf(TEXT("Inside points away from the center with magnitude 50: %s"), *In.Sum.ToString()), In.Sum.Equals(FVector(0, 50, 0), 1e-3));

	const FVector Diagonal = Center + FVector(-100, 0, 100);
	TestTrue(TEXT("Diagonal direction"), Snapshot.Evaluate(Diagonal).Sum.Equals(FVector(-1, 0, 1).GetSafeNormal() * 50.0, 1e-3));

	const FFieldSample Out = Snapshot.Evaluate(Center + FVector(301, 0, 0));
	TestEqual(TEXT("Outside the sphere: no contribution"), Out.Contributions, 0);
	TestTrue(TEXT("Outside value is zero"), Out.Sum.IsZero());

	const PCGExTensor::FTensorSample T = PCGUtilsExTensorPhysicsField::MakeTensorSample(Out, FPCGUtilsExTensorPhysicsFieldConfig(), FTransform::Identity);
	TestEqual(TEXT("No influence gives no tensor sample (Effectors 0)"), T.Effectors, 0);
	TestFalse(TEXT("No NaN outside"), T.DirectionAndSize.ContainsNaN() || T.Rotation.ContainsNaN());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPhysicsFieldOverlapTest, "PCGUtils.PCGExInterop.PhysicsField.Overlap", PCGUtilsPhysicsFieldTests::Flags)
bool FPCGUtilsPhysicsFieldOverlapTest::RunTest(const FString&)
{
	FFieldSnapshot Snapshot(EFieldPhysicsType::Field_LinearVelocity);
	Add(Snapshot, UniformCommand(EFieldPhysicsType::Field_LinearVelocity, FVector(1, 0, 0), 100.f));
	Add(Snapshot, UniformCommand(EFieldPhysicsType::Field_LinearVelocity, FVector(0, 1, 0), 100.f));

	FString Reason;
	TestFalse(TEXT("A Linear Force command is excluded from a Linear Velocity snapshot"),
		Snapshot.AddCommand(UniformCommand(EFieldPhysicsType::Field_LinearForce, FVector(0, 0, 1), 1000.f), TEXT("force"), ECommandOrigin::Synthetic, false, Reason));
	TestTrue(TEXT("The reason names the target"), Reason.Contains(TEXT("LinearForce")) || Reason.Contains(TEXT("Force")));

	TestFalse(TEXT("A scalar root is excluded"),
		Snapshot.AddCommand(FFieldSystemCommand(EFieldPhysicsType::Field_LinearVelocity, new FUniformScalar(1.f)), TEXT("scalar"), ECommandOrigin::Synthetic, false, Reason));

	const FFieldSample Sum = Snapshot.Evaluate(FVector(5, 5, 5));
	TestEqual(TEXT("Two overlapping fields contribute"), Sum.Contributions, 2);
	TestTrue(TEXT("Overlap is an additive sum"), Sum.Sum.Equals(FVector(100, 100, 0), 1e-3));

	FFieldSnapshot Opposed(EFieldPhysicsType::Field_LinearVelocity);
	Add(Opposed, UniformCommand(EFieldPhysicsType::Field_LinearVelocity, FVector(1, 0, 0), 100.f));
	Add(Opposed, UniformCommand(EFieldPhysicsType::Field_LinearVelocity, FVector(-1, 0, 0), 100.f));
	const FFieldSample Cancel = Opposed.Evaluate(FVector::ZeroVector);
	TestEqual(TEXT("Cancelling fields still count as two contributions"), Cancel.Contributions, 2);
	const PCGExTensor::FTensorSample T = PCGUtilsExTensorPhysicsField::MakeTensorSample(Cancel, FPCGUtilsExTensorPhysicsFieldConfig(), FTransform::Identity);
	TestEqual(TEXT("Cancelled sample keeps Effectors"), T.Effectors, 2);
	TestTrue(TEXT("Cancelled sample is zero with identity rotation, no NaN"), T.DirectionAndSize.IsNearlyZero() && T.Rotation.Equals(FQuat::Identity) && !T.Rotation.ContainsNaN());

	FFieldSnapshot Empty(EFieldPhysicsType::Field_LinearVelocity);
	TestEqual(TEXT("Empty snapshot: no contributions"), Empty.Evaluate(FVector::ZeroVector).Contributions, 0);

	FFieldSnapshot Random(EFieldPhysicsType::Field_LinearVelocity);
	TestFalse(TEXT("Random Vector graphs are rejected by default"),
		Random.AddCommand(FFieldSystemCommand(EFieldPhysicsType::Field_LinearVelocity, new FRandomVector(1.f)), TEXT("random"), ECommandOrigin::Synthetic, false, Reason));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPhysicsFieldOwnershipAndThreadsTest, "PCGUtils.PCGExInterop.PhysicsField.OwnershipAndThreads", PCGUtilsPhysicsFieldTests::Flags)
bool FPCGUtilsPhysicsFieldOwnershipAndThreadsTest::RunTest(const FString&)
{
	const FVector Center(0, 0, 0);
	FFieldSnapshot Snapshot(EFieldPhysicsType::Field_LinearVelocity);
	{
		const FFieldSystemCommand Source = BoundedRadialCommand(Center, 500.f, 10.f);
		Add(Snapshot, Source);
		TestNotEqual(TEXT("The snapshot owns a copy of the graph"), static_cast<const FFieldNodeBase*>(Snapshot.GetCommand(0).Command->RootNode.Get()), static_cast<const FFieldNodeBase*>(Source.RootNode.Get()));
	} // Source destroyed here
	Add(Snapshot, UniformCommand(EFieldPhysicsType::Field_LinearVelocity, FVector(0, 0, 1), 3.f));

	constexpr int32 NumProbes = 20000;
	TArray<FVector> Probes;
	FRandomStream Stream(7);
	for (int32 i = 0; i < NumProbes; i++)
	{
		Probes.Add(FVector(Stream.FRandRange(-800, 800), Stream.FRandRange(-800, 800), Stream.FRandRange(-800, 800)));
	}

	TArray<FFieldSample> Serial;
	Serial.SetNum(NumProbes);
	for (int32 i = 0; i < NumProbes; i++)
	{
		Serial[i] = Snapshot.Evaluate(Probes[i]);
	}

	TArray<FFieldSample> Parallel;
	Parallel.SetNum(NumProbes);
	ParallelFor(NumProbes, [&](const int32 i) { Parallel[i] = Snapshot.Evaluate(Probes[i]); });

	int32 Mismatches = 0;
	int32 Inside = 0;
	for (int32 i = 0; i < NumProbes; i++)
	{
		if (Serial[i].Contributions != Parallel[i].Contributions || !Serial[i].Sum.Equals(Parallel[i].Sum, 0.0))
		{
			Mismatches++;
		}
		Inside += Serial[i].Contributions == 2 ? 1 : 0;
	}
	TestEqual(TEXT("Parallel evaluation matches serial evaluation exactly"), Mismatches, 0);
	TestTrue(TEXT("Some probes are inside the sphere, some outside"), Inside > 0 && Inside < NumProbes);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPhysicsFieldPCGExSamplerTest, "PCGUtils.PCGExInterop.PhysicsField.PCGExSampler", PCGUtilsPhysicsFieldTests::Flags)
bool FPCGUtilsPhysicsFieldPCGExSamplerTest::RunTest(const FString&)
{
	// The physics field factory and a stock Constant tensor, blended by the stock PCGEx sampler.
	TSharedPtr<FFieldSnapshot> Snapshot = MakeShared<FFieldSnapshot>(EFieldPhysicsType::Field_LinearVelocity);
	Add(*Snapshot, BoundedRadialCommand(FVector::ZeroVector, 200.f, 10.f));

	UPCGUtilsExTensorPhysicsFieldFactory* FieldFactory = NewObject<UPCGUtilsExTensorPhysicsFieldFactory>();
	FieldFactory->Snapshot = Snapshot;
	FieldFactory->Config.Init(nullptr);
	FieldFactory->BaseConfig = FieldFactory->Config;

	UPCGExTensorConstantFactory* ConstantFactory = NewObject<UPCGExTensorConstantFactory>();
	ConstantFactory->Config.Direction = FVector(0, 0, 1);
	ConstantFactory->Config.PotencyValue.Input = EPCGExInputValueType::Constant;
	ConstantFactory->Config.PotencyValue.Constant = 10.0;
	ConstantFactory->Config.WeightValue.Input = EPCGExInputValueType::Constant;
	ConstantFactory->Config.WeightValue.Constant = 1.0;
	ConstantFactory->Config.Init(nullptr);
	ConstantFactory->BaseConfig = ConstantFactory->Config;

	UPCGExTensorFactoryData* AsBase = FieldFactory;
	UPCGExTensorFactoryData* ConstantBase = ConstantFactory;
	TArray<TSharedPtr<PCGExTensorOperation>> Ops;
	Ops.Add(AsBase->CreateOperation(nullptr));
	Ops.Add(ConstantBase->CreateOperation(nullptr));
	if (!TestTrue(TEXT("Both operations created"), Ops[0].IsValid() && Ops[1].IsValid()))
	{
		return false;
	}

	UPCGExTensorSampler* Sampler = NewObject<UPCGExTensorSampler>();
	bool bSuccess = false;

	const PCGExTensor::FTensorSample Inside = Sampler->Sample(Ops, 0, FTransform(FVector(100, 0, 0)), bSuccess);
	TestTrue(TEXT("Inside the field the sampler succeeds"), bSuccess);
	TestEqual(TEXT("Both tensors contribute inside"), Inside.Effectors, 2);
	TestTrue(*FString::Printf(TEXT("Weighted blend of (10,0,0) and (0,0,10): %s"), *Inside.DirectionAndSize.ToString()), Inside.DirectionAndSize.Equals(FVector(5, 0, 5), 1e-3));

	const PCGExTensor::FTensorSample Outside = Sampler->Sample(Ops, 0, FTransform(FVector(1000, 0, 0)), bSuccess);
	TestEqual(TEXT("Outside the field only the constant contributes"), Outside.Effectors, 1);
	TestTrue(TEXT("Outside the sample is the constant"), Outside.DirectionAndSize.Equals(FVector(0, 0, 10), 1e-3));

	TArray<TSharedPtr<PCGExTensorOperation>> FieldOnly = {Ops[0]};
	Sampler->Sample(FieldOnly, 0, FTransform(FVector(1000, 0, 0)), bSuccess);
	TestFalse(TEXT("Field alone, outside: the sampler fails, so extrusion stops"), bSuccess);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPhysicsFieldActorCaptureTest, "PCGUtils.PCGExInterop.PhysicsField.ActorCapture", PCGUtilsPhysicsFieldTests::Flags)
bool FPCGUtilsPhysicsFieldActorCaptureTest::RunTest(const FString&)
{
	FScopedWorld Scoped(EWorldType::Editor); // no PIE, no BeginPlay, no simulation
	UWorld* World = Scoped.World;
	const FName Tag(TEXT("PCGPhysicsField"));

	// A: construction field registered with Add Construction Field.
	AActor* Construction = World->SpawnActor<AActor>();
	Construction->Tags.Add(Tag);
	UFieldSystemComponent* FieldComponent = NewObject<UFieldSystemComponent>(Construction, TEXT("Field"));
	FieldComponent->RegisterComponent();
	UUniformVector* Uniform = NewObject<UUniformVector>(Construction, TEXT("Uniform"));
	Uniform->RegisterComponent();
	Uniform->Magnitude = 200.f;
	Uniform->Direction = FVector(1, 0, 0);
	FieldComponent->AddFieldCommand(true, EFieldPhysicsType::Field_LinearVelocity, nullptr, Uniform);
	UUniformVector* ForceNode = NewObject<UUniformVector>(Construction, TEXT("Force"));
	ForceNode->RegisterComponent();
	ForceNode->Magnitude = 999.f;
	ForceNode->Direction = FVector(0, 0, 1);
	FieldComponent->AddFieldCommand(true, EFieldPhysicsType::Field_LinearForce, nullptr, ForceNode);

	// B: field node graph with no command (adapter), a culled radial vector.
	AActor* NodesOnly = World->SpawnActor<AActor>();
	NodesOnly->Tags.Add(Tag);
	URadialFalloff* Sphere = NewObject<URadialFalloff>(NodesOnly, TEXT("Sphere"));
	Sphere->Magnitude = 1.f; Sphere->MinRange = 0.f; Sphere->MaxRange = 1.f; Sphere->Default = 0.f; Sphere->Radius = 100.f;
	Sphere->Position = FVector(0, 0, 1000);
	Sphere->Falloff = EFieldFalloffType::Field_FallOff_None;
	URadialVector* Radial = NewObject<URadialVector>(NodesOnly, TEXT("Radial"));
	Radial->Magnitude = 30.f;
	Radial->Position = FVector(0, 0, 1000);
	UCullingField* Culling = NewObject<UCullingField>(NodesOnly, TEXT("Culling"));
	Culling->Culling = Sphere;
	Culling->Field = Radial;
	Culling->Operation = EFieldCullingOperationType::Field_Culling_Outside;
	for (UActorComponent* C : TArray<UActorComponent*>{Sphere, Radial, Culling}) { C->RegisterComponent(); }

	// C: an untagged actor that must be ignored.
	AActor* Untagged = World->SpawnActor<AActor>();
	UFieldSystemComponent* OtherComponent = NewObject<UFieldSystemComponent>(Untagged, TEXT("Field"));
	OtherComponent->RegisterComponent();
	UUniformVector* OtherUniform = NewObject<UUniformVector>(Untagged, TEXT("Uniform"));
	OtherUniform->RegisterComponent();
	OtherUniform->Magnitude = 5000.f;
	OtherComponent->AddFieldCommand(true, EFieldPhysicsType::Field_LinearVelocity, nullptr, OtherUniform);

	TestEqual(TEXT("Add Construction Field fills BufferCommands in an editor world"), FieldComponent->BufferCommands.GetNumCommands(), 2);

	// The same field registered again (as a re-run construction script would) must not double the value.
	UUniformVector* Repeat = NewObject<UUniformVector>(Construction, TEXT("Repeat"));
	Repeat->RegisterComponent();
	Repeat->Magnitude = 200.f;
	Repeat->Direction = FVector(1, 0, 0);
	FieldComponent->AddFieldCommand(true, EFieldPhysicsType::Field_LinearVelocity, nullptr, Repeat);

	FCaptureOptions Options;
	Options.ActorTag = Tag;
	{
		FFieldSnapshot Snapshot(EFieldPhysicsType::Field_LinearVelocity);
		FCaptureReport Report;
		CaptureWorld(World, Options, Snapshot, Report);
		AddInfo(Report.Summary());
		TestEqual(TEXT("Construction only: 2 tagged actors"), Report.Actors, 2);
		TestEqual(TEXT("Construction only: the velocity command is captured"), Snapshot.Num(), 1);
		TestTrue(TEXT("The repeated identical field is reported once"), Report.Summary().Contains(TEXT("counted once")));
		TestEqual(TEXT("The force command is skipped as another target"), Report.SkippedOtherTarget, 1);
		TestTrue(TEXT("Captured value is the uniform velocity, not the untagged actor's"), Snapshot.Evaluate(FVector(0, 0, 1000)).Sum.Equals(FVector(200, 0, 0), 1e-3));

		Uniform->Magnitude = 400.f; // editing the source after capture does not change the snapshot
		Repeat->Magnitude = 400.f;
		TestTrue(TEXT("Snapshot is independent of later edits"), Snapshot.Evaluate(FVector::ZeroVector).Sum.Equals(FVector(200, 0, 0), 1e-3));
	}
	{
		FFieldSnapshot Recaptured(EFieldPhysicsType::Field_LinearVelocity);
		FCaptureReport Report;
		CaptureWorld(World, Options, Recaptured, Report);
		TestTrue(TEXT("Recapture sees the edit"), Recaptured.Evaluate(FVector::ZeroVector).Sum.Equals(FVector(400, 0, 0), 1e-3));
	}
	{
		Options.RootMode = EPCGUtilsFieldNodeRootMode::UnreferencedRoots;
		FFieldSnapshot Snapshot(EFieldPhysicsType::Field_LinearVelocity);
		FCaptureReport Report;
		CaptureWorld(World, Options, Snapshot, Report);
		AddInfo(Report.Summary());
		TestEqual(TEXT("Unreferenced roots add the culling graph only (used roots are not doubled)"), Snapshot.Num(), 2);
		const FFieldSample Near = Snapshot.Evaluate(FVector(0, 50, 1000));
		TestEqual(TEXT("Near the sphere both fields contribute"), Near.Contributions, 2);
		TestTrue(*FString::Printf(TEXT("Sum of uniform (400,0,0) and radial (0,30,0): %s"), *Near.Sum.ToString()), Near.Sum.Equals(FVector(400, 30, 0), 1e-3));
	}
	{
		Options.RootMode = EPCGUtilsFieldNodeRootMode::TaggedComponents;
		Options.RootComponentTag = TEXT("PCGFieldRoot");
		Options.bConstructionFields = false;
		FFieldSnapshot Snapshot(EFieldPhysicsType::Field_LinearVelocity);
		FCaptureReport Report;
		CaptureWorld(World, Options, Snapshot, Report);
		TestEqual(TEXT("Tagged mode with nothing tagged captures nothing"), Snapshot.Num(), 0);
		Culling->ComponentTags.Add(TEXT("PCGFieldRoot"));
		FFieldSnapshot Tagged(EFieldPhysicsType::Field_LinearVelocity);
		CaptureWorld(World, Options, Tagged, Report);
		TestEqual(TEXT("Tagged mode captures the tagged root"), Tagged.Num(), 1);
	}
	return true;
}

/**
 * Evidence, not a behaviour contract: what an unmodified FS_MasterField gives in an editor world without PIE.
 * Writes Saved/PhysicsFieldEvidence/FS_MasterField.txt.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPhysicsFieldActorsPinTest, "PCGUtils.PCGExInterop.PhysicsField.FieldActorsPin", PCGUtilsPhysicsFieldTests::Flags)
bool FPCGUtilsPhysicsFieldActorsPinTest::RunTest(const FString&)
{
	using namespace PCGUtilsExTensorPhysicsField;

	// The node's pins: Field Actors first, then the base's pins.
	const UPCGUtilsExCreateTensorPhysicsFieldSettings* Settings = GetDefault<UPCGUtilsExCreateTensorPhysicsFieldSettings>();
	const TArray<FPCGPinProperties> Pins = Settings->InputPinProperties();
	if (!TestTrue(TEXT("The node has input pins"), Pins.Num() >= 2)) { return false; }
	TestEqual(TEXT("Field Actors is the first input pin"), Pins[0].Label, FieldActorsPinLabel);
	TestTrue(TEXT("Field Actors is a required pin, so an unconnected node does not run"), Pins[0].PinStatus == EPCGPinStatus::Required);

	FScopedWorld Scoped(EWorldType::Editor);
	UWorld* World = Scoped.World;
	auto MakeFieldActor = [World](const FVector& Direction, const float Magnitude)
	{
		AActor* Actor = World->SpawnActor<AActor>(); // no tag: the pin selects it
		UFieldSystemComponent* Field = NewObject<UFieldSystemComponent>(Actor, TEXT("Field"));
		Field->RegisterComponent();
		UUniformVector* Uniform = NewObject<UUniformVector>(Actor, TEXT("Uniform"));
		Uniform->RegisterComponent();
		Uniform->Magnitude = Magnitude;
		Uniform->Direction = Direction;
		Field->AddFieldCommand(true, EFieldPhysicsType::Field_LinearVelocity, nullptr, Uniform);
		return Actor;
	};
	AActor* A = MakeFieldActor(FVector(1, 0, 0), 100.f);
	AActor* B = MakeFieldActor(FVector(0, 1, 0), 50.f);
	AActor* NotListed = MakeFieldActor(FVector(0, 0, 1), 9000.f);

	const FName Attribute(TEXT("ActorReference"));
	UPCGParamData* Paths = NewObject<UPCGParamData>();
	FPCGMetadataAttribute<FSoftObjectPath>* PathAttribute = Paths->Metadata->CreateAttribute<FSoftObjectPath>(Attribute, FSoftObjectPath(), false, false);
	for (const FSoftObjectPath& Value : {FSoftObjectPath(A), FSoftObjectPath(A), FSoftObjectPath(), FSoftObjectPath(TEXT("/Game/Nowhere.Nowhere:PersistentLevel.Missing")), FSoftObjectPath(A->GetRootComponent() ? static_cast<UObject*>(A->GetRootComponent()) : static_cast<UObject*>(A->FindComponentByClass<UFieldSystemComponent>()))})
	{
		PathAttribute->SetValue(Paths->Metadata->AddEntry(), Value);
	}
	UPCGParamData* Strings = NewObject<UPCGParamData>(); // the same attribute as a string
	FPCGMetadataAttribute<FString>* StringAttribute = Strings->Metadata->CreateAttribute<FString>(Attribute, FString(), false, false);
	StringAttribute->SetValue(Strings->Metadata->AddEntry(), FSoftObjectPath(B).ToString());

	TArray<FPCGTaggedData> Inputs;
	Inputs.AddDefaulted_GetRef().Data = Paths;
	Inputs.AddDefaulted_GetRef().Data = Strings;

	FFieldActorReadResult Read;
	if (!TestTrue(TEXT("Soft object path and string inputs are read"), ReadFieldActors(Inputs, World, Attribute, Read)))
	{
		AddError(Read.Error.ToString());
		return false;
	}
	for (const FText& Warning : Read.Warnings) { AddInfo(Warning.ToString()); }
	TestEqual(TEXT("Two distinct actors, in pin order"), Read.Actors.Num(), 2);
	TestTrue(TEXT("A then B"), Read.Actors.Num() == 2 && Read.Actors[0] == A && Read.Actors[1] == B);
	TestEqual(TEXT("The repeated A is counted once"), Read.Repeats, 1);
	TestEqual(TEXT("Empty, unresolved and non-actor entries each warn"), Read.Warnings.Num(), 3);
	TestTrue(TEXT("The unresolved warning names input 0, entry 3 and the path"), Read.Warnings.Num() == 3 && Read.Warnings[1].ToString().Contains(TEXT("input 0, entry 3")) && Read.Warnings[1].ToString().Contains(TEXT("Missing")));
	TestTrue(TEXT("The non-actor warning says so"), Read.Warnings.Num() == 3 && Read.Warnings[2].ToString().Contains(TEXT("not an actor")));

	FFieldSnapshot Snapshot(EFieldPhysicsType::Field_LinearVelocity);
	FCaptureReport Report;
	for (const AActor* Actor : Read.Actors) { CaptureActor(Actor, FCaptureOptions(), Snapshot, Report); }
	TestTrue(TEXT("Only the connected actors' fields are sampled: (100,50,0)"), Snapshot.Evaluate(FVector::ZeroVector).Sum.Equals(FVector(100, 50, 0), 1e-3));

	{
		FFieldActorReadResult Missing;
		TestFalse(TEXT("A wrong attribute name fails"), ReadFieldActors(Inputs, World, TEXT("Nope"), Missing));
		TestTrue(TEXT("The error names input 0 and the attribute"), Missing.Error.ToString().Contains(TEXT("input 0")) && Missing.Error.ToString().Contains(TEXT("'Nope'")));
	}
	{
		UPCGParamData* Ints = NewObject<UPCGParamData>();
		FPCGMetadataAttribute<int32>* IntAttribute = Ints->Metadata->CreateAttribute<int32>(Attribute, 0, false, false);
		IntAttribute->SetValue(Ints->Metadata->AddEntry(), 3);
		TArray<FPCGTaggedData> Bad;
		Bad.AddDefaulted_GetRef().Data = Ints;
		FFieldActorReadResult WrongType;
		TestFalse(TEXT("An integer attribute fails"), ReadFieldActors(Bad, World, Attribute, WrongType));
		TestTrue(TEXT("The error says which type is needed"), WrongType.Error.ToString().Contains(TEXT("soft object path or a string")));
	}
	(void)NotListed;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPhysicsFieldMasterFieldEvidenceTest, "PCGUtils.PCGExInterop.PhysicsField.MasterFieldEvidence", PCGUtilsPhysicsFieldTests::Flags)
bool FPCGUtilsPhysicsFieldMasterFieldEvidenceTest::RunTest(const FString&)
{
	UClass* MasterClass = LoadClass<AActor>(nullptr, TEXT("/Engine/EditorResources/FieldNodes/FS_MasterField.FS_MasterField_C"));
	if (!TestNotNull(TEXT("FS_MasterField loads"), MasterClass))
	{
		return false;
	}

	TArray<FString> Lines;
	Lines.Add(FString::Printf(TEXT("Class: %s (parent %s)"), *MasterClass->GetPathName(), *GetNameSafe(MasterClass->GetSuperClass())));

#if WITH_EDITORONLY_DATA
	if (const UBlueprint* Blueprint = Cast<UBlueprint>(MasterClass->ClassGeneratedBy))
	{
		for (const FBPVariableDescription& Var : Blueprint->NewVariables)
		{
			Lines.Add(FString::Printf(TEXT("Var %s : %s %s = %s"), *Var.VarName.ToString(), *Var.VarType.PinCategory.ToString(),
				*GetNameSafe(Var.VarType.PinSubCategoryObject.Get()), *Var.DefaultValue));
		}
		TArray<UEdGraph*> Graphs;
		Graphs.Append(Blueprint->UbergraphPages);
		Graphs.Append(Blueprint->FunctionGraphs);
		Graphs.Append(Blueprint->MacroGraphs);
		for (const UEdGraph* Graph : Graphs)
		{
			Lines.Add(FString::Printf(TEXT("== Graph %s (%d nodes)"), *Graph->GetName(), Graph->Nodes.Num()));
			for (const UEdGraphNode* Node : Graph->Nodes)
			{
				Lines.Add(FString::Printf(TEXT("   [%s] %s"), *Node->GetClass()->GetName(), *Node->GetNodeTitle(ENodeTitleType::ListView).ToString().Replace(TEXT("\n"), TEXT(" | "))));
			}
		}
	}
#endif

	FScopedWorld Scoped(EWorldType::Editor);
	AActor* Master = Scoped.World->SpawnActor<AActor>(MasterClass, FTransform(FVector(0, 0, 100)));
	if (!TestNotNull(TEXT("FS_MasterField spawns in an editor world (construction script runs)"), Master))
	{
		return false;
	}
	Master->Tags.Add(TEXT("PCGPhysicsField"));

	Lines.Add(TEXT("== Components after construction (editor world, no BeginPlay)"));
	for (const UActorComponent* Component : Master->GetComponents())
	{
		FString Line = FString::Printf(TEXT("   %s : %s"), *Component->GetName(), *Component->GetClass()->GetName());
		if (const UFieldSystemComponent* Field = Cast<UFieldSystemComponent>(Component))
		{
			Line += FString::Printf(TEXT("  BufferCommands=%d ConstructionCommands=%d GetConstructionFields=%d FieldSystemAsset=%s"),
				Field->BufferCommands.GetNumCommands(), Field->ConstructionCommands.GetNumCommands(), Field->GetConstructionFields().Num(), *GetNameSafe(Field->GetFieldSystem()));
		}
		if (Component->IsA<UFieldNodeBase>())
		{
			for (TFieldIterator<FObjectPropertyBase> It(Component->GetClass()); It; ++It)
			{
				if (It->PropertyClass && It->PropertyClass->IsChildOf(UFieldNodeBase::StaticClass()))
				{
					Line += FString::Printf(TEXT("  %s->%s"), *It->GetName(), *GetNameSafe(It->GetObjectPropertyValue_InContainer(Component)));
				}
			}
		}
		Lines.Add(Line);
	}

	for (const EPCGUtilsFieldVectorTarget Target : {EPCGUtilsFieldVectorTarget::LinearVelocity, EPCGUtilsFieldVectorTarget::LinearForce, EPCGUtilsFieldVectorTarget::AngularVelocity})
	{
		for (const EPCGUtilsFieldNodeRootMode Mode : {EPCGUtilsFieldNodeRootMode::Off, EPCGUtilsFieldNodeRootMode::UnreferencedRoots})
		{
			FCaptureOptions Options;
			Options.ActorTag = TEXT("PCGPhysicsField");
			Options.RootMode = Mode;
			FFieldSnapshot Snapshot(ToPhysicsType(Target));
			FCaptureReport Report;
			CaptureActor(Master, Options, Snapshot, Report);
			Lines.Add(FString::Printf(TEXT("== Capture target=%s roots=%s: %s"), *UEnum::GetValueAsString(Target), *UEnum::GetValueAsString(Mode), *Report.Summary()));
			for (int32 i = 0; i < Snapshot.Num(); i++)
			{
				const FCapturedCommand& C = Snapshot.GetCommand(i);
				Lines.Add(FString::Printf(TEXT("   command %s nodes=%d time=%d random=%d unknown=%d"), *C.SourceLabel, C.Traits.NumNodes, C.Traits.bUsesTime, C.Traits.bRandom, C.Traits.bUnknownNode));
			}
			for (const FVector& Offset : {FVector::ZeroVector, FVector(100, 0, 0), FVector(0, 300, 0), FVector(5000, 0, 0)})
			{
				const FFieldSample S = Snapshot.Evaluate(FVector(0, 0, 100) + Offset);
				Lines.Add(FString::Printf(TEXT("   at actor+%s: %d contribution(s), %s"), *Offset.ToString(), S.Contributions, *S.Sum.ToString()));
			}
		}
	}

	// Play capture: a copy of the actor is played in a private world and what it sends to Chaos is recorded.
	auto SetBool = [Master](const TCHAR* Name, const bool bValue)
	{
		if (const FBoolProperty* Property = FindFProperty<FBoolProperty>(Master->GetClass(), Name))
		{
			Property->SetPropertyValue_InContainer(Master, bValue);
			return true;
		}
		return false;
	};
	auto DumpPlay = [&](const TCHAR* Title)
	{
		FFieldSnapshot Snapshot;
		FCaptureReport Report;
		const AActor* Source = Master;
		CaptureActorsAtPlay(MakeArrayView(&Source, 1), FPlayCaptureOptions{5.f, true}, Snapshot, Report);
		Lines.Add(FString::Printf(TEXT("== Play capture (%s): %s"), Title, *Report.Summary()));
		for (int32 i = 0; i < Snapshot.Num(); i++)
		{
			const FCapturedCommand& C = Snapshot.GetCommand(i);
			Lines.Add(FString::Printf(TEXT("   command %s nodes=%d time=%d random=%d unknown=%d"), *C.SourceLabel, C.Traits.NumNodes, C.Traits.bUsesTime, C.Traits.bRandom, C.Traits.bUnknownNode));
		}
		FFieldSample AtActor;
		for (const FVector& Offset : {FVector::ZeroVector, FVector(30, 0, 0), FVector(0, 30, 10), FVector(50000, 0, 0)})
		{
			const FFieldSample S = Snapshot.Evaluate(FVector(0, 0, 100) + Offset);
			Lines.Add(FString::Printf(TEXT("   at actor+%s: %d contribution(s), %s"), *Offset.ToString(), S.Contributions, *S.Sum.ToString()));
			if (Offset.X == 30) { AtActor = S; }
		}
		for (int32 i = Lines.Num() - 6; i < Lines.Num(); i++) { if (i >= 0) { AddInfo(Lines[i]); } }
		return TPair<int32, FFieldSample>(Snapshot.Num(), AtActor);
	};
	DumpPlay(TEXT("defaults"));
	TestTrue(TEXT("FS_MasterField has UseDirectionalVector"), SetBool(TEXT("UseDirectionalVector"), true));
	SetBool(TEXT("UseRadialVector"), false);
	SetBool(TEXT("UseNoise"), false);
	const TPair<int32, FFieldSample> Directional = DumpPlay(TEXT("directional"));
	TestTrue(TEXT("A played copy of a directional FS_MasterField sends a vector field"), Directional.Key > 0);
	TestTrue(TEXT("The field has a value next to the actor"), Directional.Value.Contributions > 0 && !Directional.Value.Sum.IsNearlyZero());
	SetBool(TEXT("UseDirectionalVector"), false);
	SetBool(TEXT("UseRadialVector"), true);
	const TPair<int32, FFieldSample> Radial = DumpPlay(TEXT("radial"));
	TestTrue(TEXT("A played copy of a radial FS_MasterField sends a vector field"), Radial.Key > 0);
	TestEqual(TEXT("Playing copies leaves the source actor's world alone"), Master->HasActorBegunPlay(), false);

	const FString Path = FPaths::ProjectSavedDir() / TEXT("PhysicsFieldEvidence/FS_MasterField.txt");
	FFileHelper::SaveStringArrayToFile(Lines, *Path);
	AddInfo(FString::Printf(TEXT("FS_MasterField evidence written to %s"), *Path));
	return true;
}

#endif
