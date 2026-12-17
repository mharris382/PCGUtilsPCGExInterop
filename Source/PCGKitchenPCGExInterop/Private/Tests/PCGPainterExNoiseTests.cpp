// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "Conversions/PCGUtilsConversionRegistry.h"
#include "Core/PCGExNoise3DFactoryProvider.h"
#include "Core/PCGExNoise3DOperation.h"
#include "Data/Registry/PCGDataTypeRegistry.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Attributes/PCGDynMeshPaintVertexColor.h"
#include "Factories/PCGUtilsDynMeshVertexValueFactory.h"
#include "Painters/PCGPainterExNoise.h"
#include "PCGCommon.h"
#include "PCGContext.h"
#include "PCGEdge.h"
#include "PCGGraph.h"
#include "PCGModule.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGParamData.h"
#include "UObject/Package.h"

/**
 * PainterEx | Noise: PCGEx Noise3D definitions painted per DynMesh vertex, the node drawn compact, and its automatic
 * insertion when a noise is wired onto a Painter pin.
 */
namespace PCGPainterExNoiseTests
{
	constexpr EAutomationTestFlags PainterExNoiseTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	/** A Noise3D definition of the named PCGEx factory class, default config. The concrete classes are not exported. */
	UPCGExNoise3DFactoryData* MakeNoise(const TCHAR* ClassName)
	{
		UClass* Class = FindObject<UClass>(nullptr, *FString::Printf(TEXT("/Script/PCGExNoise3D.%s"), ClassName));
		return Class ? NewObject<UPCGExNoise3DFactoryData>(GetTransientPackage(), Class) : nullptr;
	}

	/** A 5x5 grid of vertices 37 units apart, so neighbouring samples land on clearly different noise. */
	UE::Geometry::FDynamicMesh3 MakeNoiseGrid()
	{
		UE::Geometry::FDynamicMesh3 Mesh;
		for (int32 Y = 0; Y < 5; ++Y)
		{
			for (int32 X = 0; X < 5; ++X)
			{
				Mesh.AppendVertex(FVector3d(X * 37.0, Y * 37.0, 11.0));
			}
		}
		for (int32 Y = 0; Y < 4; ++Y)
		{
			for (int32 X = 0; X < 4; ++X)
			{
				const int32 A = Y * 5 + X, B = A + 1, C = A + 6, D = A + 5;
				Mesh.AppendTriangle(A, B, C);
				Mesh.AppendTriangle(A, C, D);
			}
		}
		return Mesh;
	}

	TSharedPtr<FPCGUtilsDynMeshPainterOperation> PrepareNoise(
		const UPCGUtilsDynMeshPainterFactoryData* Factory, const FPCGUtilsDynMeshPainterEvaluationContext& Context)
	{
		TSharedPtr<FPCGUtilsDynMeshPainterOperation> Operation = Factory->CreateOperation(nullptr);
		if (!Operation || !Operation->Initialize(Context) || !Operation->Prepare(Context))
		{
			return nullptr;
		}
		return Operation;
	}

	FPCGUtilsDynMeshPainterValue EvaluateNoiseAt(const FPCGUtilsDynMeshPainterOperation& Operation, int32 VertexID)
	{
		FPCGUtilsDynMeshPainterSample Sample;
		Sample.VertexID = VertexID;
		return Operation.Evaluate(Sample);
	}

	/** Runs the node's element to completion with Inputs on its Noises pin, and returns its outputs. */
	TArray<FPCGTaggedData> RunPainterExNoise(UPCGPainterExNoiseProviderSettings* Settings, const TArray<const UPCGData*>& Inputs)
	{
		FPCGDataCollection Input;
		for (const UPCGData* Data : Inputs)
		{
			FPCGTaggedData& Tagged = Input.TaggedData.Emplace_GetRef();
			Tagged.Pin = PCGPainterExNoisePins::NoisesLabel;
			Tagged.Data = Data;
		}
		Input.TaggedData.Emplace_GetRef().Data = Settings;
		const FPCGElementPtr Element = Settings->GetElement();
		TUniquePtr<FPCGContext> Context(Element->Initialize(FPCGInitializeElementParams(&Input, nullptr, nullptr)));
		Context->AsyncState.bIsRunningOnMainThread = true;
		Context->AsyncState.NumAvailableTasks = 1;
		for (int32 Iteration = 0; Iteration < 32; ++Iteration)
		{
			if (Element->Execute(Context.Get()))
			{
				return Context->OutputData.TaggedData;
			}
		}
		return {};
	}

	const UPCGPainterExNoiseFactoryData* FindNoisePainter(const TArray<FPCGTaggedData>& Outputs)
	{
		for (const FPCGTaggedData& Output : Outputs)
		{
			if (const UPCGPainterExNoiseFactoryData* Painter = Cast<UPCGPainterExNoiseFactoryData>(Output.Data))
			{
				return Painter;
			}
		}
		return nullptr;
	}

	bool NoisePinsConnected(const UPCGPin* From, const UPCGPin* To)
	{
		if (!From || !To)
		{
			return false;
		}
		for (const TObjectPtr<UPCGEdge>& Edge : From->Edges)
		{
			if (Edge && Edge->GetOtherPin(From) == To)
			{
				return true;
			}
		}
		return false;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGPainterExNoiseSamplesTest,
	"PCGUtils.PCGExInterop.PainterExNoise.Samples",
	PCGPainterExNoiseTests::PainterExNoiseTestFlags)

bool FPCGPainterExNoiseSamplesTest::RunTest(const FString&)
{
	using namespace PCGPainterExNoiseTests;

	UPCGExNoise3DFactoryData* Perlin = MakeNoise(TEXT("PCGExNoise3DFactoryPerlin"));
	UPCGExNoise3DFactoryData* Simplex = MakeNoise(TEXT("PCGExNoise3DFactorySimplex"));
	if (!TestNotNull(TEXT("A Perlin Noise3D definition can be made"), Perlin) || !TestNotNull(TEXT("A Simplex Noise3D definition can be made"), Simplex))
	{
		return false;
	}
	const TSharedPtr<FPCGExNoise3DOperation> PerlinOp = Perlin->CreateOperation(nullptr);
	const TSharedPtr<FPCGExNoise3DOperation> SimplexOp = Simplex->CreateOperation(nullptr);
	if (!TestTrue(TEXT("Both definitions make an operation"), PerlinOp.IsValid() && SimplexOp.IsValid()))
	{
		return false;
	}

	const UE::Geometry::FDynamicMesh3 Mesh = MakeNoiseGrid();
	const FTransform Placement(FVector(1000.0, -250.0, 40.0));

	UPCGPainterExNoiseFactoryData* Factory = NewObject<UPCGPainterExNoiseFactoryData>();
	Factory->Noises.Add(Perlin);

	// World space: one noise in the stack paints exactly that noise, sampled at each vertex's world position.
	{
		Factory->Space = EPCGUtilsDynMeshSpace::World;
		const FPCGUtilsDynMeshPainterEvaluationContext Context(nullptr, Mesh, Placement);
		const TSharedPtr<FPCGUtilsDynMeshPainterOperation> Op = PrepareNoise(Factory, Context);
		if (!TestNotNull(TEXT("World-space noise prepared"), Op.Get()))
		{
			return false;
		}
		TSet<float> Distinct;
		for (const int32 VertexID : Mesh.VertexIndicesItr())
		{
			const float Painted = EvaluateNoiseAt(*Op, VertexID).Scalar;
			const double Expected = PerlinOp->GetDouble(Placement.TransformPosition(FVector(Mesh.GetVertex(VertexID))));
			TestTrue(*FString::Printf(TEXT("Vertex %d paints the Perlin value at its world position (%f, expected %f)"), VertexID, Painted, Expected),
				FMath::IsNearlyEqual(static_cast<double>(Painted), Expected, 1e-5));
			Distinct.Add(Painted);
		}
		TestTrue(TEXT("The noise varies across the mesh"), Distinct.Num() > 10);

		// A sample that is not a prepared vertex is sampled on the spot.
		FPCGUtilsDynMeshPainterSample Loose;
		Loose.WorldPosition = FVector(1013.0, -201.0, 77.0);
		TestTrue(TEXT("A sample off the mesh's vertices is sampled at its world position"),
			FMath::IsNearlyEqual(static_cast<double>(Op->Evaluate(Loose).Scalar), PerlinOp->GetDouble(Loose.WorldPosition), 1e-5));
	}

	// DynMesh Local ignores the placement.
	{
		Factory->Space = EPCGUtilsDynMeshSpace::MeshLocal;
		const FPCGUtilsDynMeshPainterEvaluationContext Context(nullptr, Mesh, Placement);
		const TSharedPtr<FPCGUtilsDynMeshPainterOperation> Op = PrepareNoise(Factory, Context);
		if (TestNotNull(TEXT("Local-space noise prepared"), Op.Get()))
		{
			const double Expected = PerlinOp->GetDouble(FVector(Mesh.GetVertex(7)));
			TestTrue(TEXT("DynMesh Local samples the mesh's own coordinates"),
				FMath::IsNearlyEqual(static_cast<double>(EvaluateNoiseAt(*Op, 7).Scalar), Expected, 1e-5));
		}
	}

	// Two noises stack as Uber Noise stacks them: the default Blend mode with equal weights is their mean.
	{
		UPCGPainterExNoiseFactoryData* Stack = NewObject<UPCGPainterExNoiseFactoryData>();
		Stack->Noises = { Perlin, Simplex };
		Stack->Space = EPCGUtilsDynMeshSpace::MeshLocal;
		const FPCGUtilsDynMeshPainterEvaluationContext Context(nullptr, Mesh, FTransform::Identity);
		const TSharedPtr<FPCGUtilsDynMeshPainterOperation> Op = PrepareNoise(Stack, Context);
		if (TestNotNull(TEXT("A stack of two noises prepared"), Op.Get()))
		{
			const FVector Position(Mesh.GetVertex(18));
			const double Expected = 0.5 * (PerlinOp->GetDouble(Position) + SimplexOp->GetDouble(Position));
			TestTrue(TEXT("Two equally weighted Blend noises paint their mean"),
				FMath::IsNearlyEqual(static_cast<double>(EvaluateNoiseAt(*Op, 18).Scalar), Expected, 1e-5));
		}
	}

	// Color paints the Vector4 noise on only the chosen channels.
	{
		Factory->Space = EPCGUtilsDynMeshSpace::MeshLocal;
		Factory->ValueType = EPCGUtilsDynMeshPainterValueType::Color;
		Factory->ColorChannels.bBlue = false;
		Factory->ColorChannels.bAlpha = false;
		const FPCGUtilsDynMeshPainterEvaluationContext Context(nullptr, Mesh, FTransform::Identity);
		const TSharedPtr<FPCGUtilsDynMeshPainterOperation> Op = PrepareNoise(Factory, Context);
		if (TestNotNull(TEXT("Color noise prepared"), Op.Get()))
		{
			const FPCGUtilsDynMeshPainterValue Value = EvaluateNoiseAt(*Op, 12);
			const FVector4 Expected = PerlinOp->GetVector4(FVector(Mesh.GetVertex(12)));
			TestEqual(TEXT("Color noise defines only R and G"), static_cast<uint8>(Value.ColorChannels),
				static_cast<uint8>(EPCGUtilsDynMeshPainterColorChannel::Red | EPCGUtilsDynMeshPainterColorChannel::Green));
			TestTrue(TEXT("R is the noise's X"), FMath::IsNearlyEqual(static_cast<double>(Value.Color.X), Expected.X, 1e-5));
			TestTrue(TEXT("G is the noise's Y"), FMath::IsNearlyEqual(static_cast<double>(Value.Color.Y), Expected.Y, 1e-5));

			FPCGUtilsDynMeshPainterSample Loose;
			Loose.LocalPosition = FVector(5.0, 9.0, 3.0);
			const FVector4 LooseExpected = PerlinOp->GetVector4(Loose.LocalPosition);
			TestTrue(TEXT("A color sample off the vertices is sampled on the spot"),
				FMath::IsNearlyEqual(static_cast<double>(Op->Evaluate(Loose).Color.Y), LooseExpected.Y, 1e-5));
		}
	}

	// Errors, each naming what failed.
	{
		const FPCGUtilsDynMeshPainterEvaluationContext Context(nullptr, Mesh, FTransform::Identity);
		UPCGPainterExNoiseFactoryData* Empty = NewObject<UPCGPainterExNoiseFactoryData>();
		AddExpectedError(TEXT("none of the 0 connected Noise3D definitions produced a noise operation"), EAutomationExpectedErrorFlags::Contains, 1);
		TestNull(TEXT("An empty noise stack fails"), PrepareNoise(Empty, Context).Get());

		UPCGPainterExNoiseFactoryData* NoChannels = NewObject<UPCGPainterExNoiseFactoryData>();
		NoChannels->Noises.Add(Perlin);
		NoChannels->ValueType = EPCGUtilsDynMeshPainterValueType::Color;
		NoChannels->ColorChannels.bRed = NoChannels->ColorChannels.bGreen = NoChannels->ColorChannels.bBlue = NoChannels->ColorChannels.bAlpha = false;
		AddExpectedError(TEXT("Value Type is Color but Color Channels has no channel enabled"), EAutomationExpectedErrorFlags::Contains, 1);
		TestNull(TEXT("Color with no channel fails"), PrepareNoise(NoChannels, Context).Get());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGPainterExNoiseNodeTest,
	"PCGUtils.PCGExInterop.PainterExNoise.Node",
	PCGPainterExNoiseTests::PainterExNoiseTestFlags)

bool FPCGPainterExNoiseNodeTest::RunTest(const FString&)
{
	using namespace PCGPainterExNoiseTests;

	UPCGExNoise3DFactoryData* Perlin = MakeNoise(TEXT("PCGExNoise3DFactoryPerlin"));
	UPCGExNoise3DFactoryData* Simplex = MakeNoise(TEXT("PCGExNoise3DFactorySimplex"));
	if (!TestNotNull(TEXT("The Noise3D definitions can be made"), Perlin) || !TestNotNull(TEXT("Simplex too"), Simplex))
	{
		return false;
	}

	// Title, compact drawing and pins.
	{
		const UPCGPainterExNoiseProviderSettings* Defaults = GetDefault<UPCGPainterExNoiseProviderSettings>();
		TestEqual(TEXT("Keeps its title"), Defaults->GetDefaultNodeTitle().ToString(), FString(TEXT("PainterEx | Noise")));
		TestTrue(TEXT("PainterEx | Noise is drawn compact"), Defaults->ShouldDrawNodeCompact());
		FName Icon;
		TestTrue(TEXT("It has a compact icon"), Defaults->GetCompactNodeIcon(Icon));
		TestEqual(TEXT("The conversion arrow"), Icon, PCGNodeConstants::Icons::CompactNodeConvert);

		const TArray<FPCGPinProperties> Inputs = Defaults->AllInputPinProperties();
		const FPCGPinProperties* Noises = Inputs.FindByPredicate([](const FPCGPinProperties& Pin) { return Pin.Label == PCGPainterExNoisePins::NoisesLabel; });
		if (TestNotNull(TEXT("The Noises pin exists"), Noises))
		{
			TestTrue(TEXT("It is the first input (the conversion wires the noise to the first pin)"), &Inputs[0] == Noises);
			TestTrue(TEXT("It takes PCGEx Noise3D definitions"), Noises->AllowedTypes == FPCGDataTypeIdentifier(FPCGExDataTypeInfoNoise3D::AsId()));
			TestTrue(TEXT("It is required"), Noises->IsRequiredPin());
			TestTrue(TEXT("It takes several noises"), Noises->AllowsMultipleConnections());
		}
		const TArray<FPCGPinProperties> Outputs = Defaults->AllOutputPinProperties();
		TestTrue(TEXT("Its first output is a Painter pin"),
			Outputs.Num() > 0 && Outputs[0].AllowedTypes == FPCGDataTypeIdentifier(FPCGUtilsDynMeshPainterFactoryDataTypeInfo::AsId()));
	}

	// The node emits a Painter carrying the stack in Uber Noise's order (stable by Priority), each noise once.
	{
		Simplex->Priority = -1;
		UPCGPainterExNoiseProviderSettings* Settings = NewObject<UPCGPainterExNoiseProviderSettings>();
		Settings->Space = EPCGUtilsDynMeshSpace::MeshLocal;
		const UPCGPainterExNoiseFactoryData* Painter = FindNoisePainter(RunPainterExNoise(Settings, { Perlin, Simplex, Perlin }));
		if (TestNotNull(TEXT("The node emits a noise Painter"), Painter))
		{
			if (TestEqual(TEXT("Each noise once"), Painter->Noises.Num(), 2))
			{
				TestTrue(TEXT("The lower Priority first"), Painter->Noises[0] == Simplex && Painter->Noises[1] == Perlin);
			}
			TestEqual(TEXT("Space carried"), Painter->Space, EPCGUtilsDynMeshSpace::MeshLocal);
		}
		Simplex->Priority = 0;
	}

	// An input that is not a noise is named by index, and nothing is emitted.
	{
		UPCGPainterExNoiseProviderSettings* Settings = NewObject<UPCGPainterExNoiseProviderSettings>();
		AddExpectedError(TEXT("PainterEx | Noise: input 1 on the Noises pin is a PCGParamData; the pin takes PCGEx Noise3D definitions only."),
			EAutomationExpectedErrorFlags::Contains, 1);
		TestNull(TEXT("A wrong input emits no Painter"), FindNoisePainter(RunPainterExNoise(Settings, { Perlin, NewObject<UPCGParamData>() })));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGPainterExNoiseAutoInsertTest,
	"PCGUtils.PCGExInterop.PainterExNoise.AutoInsert",
	PCGPainterExNoiseTests::PainterExNoiseTestFlags)

bool FPCGPainterExNoiseAutoInsertTest::RunTest(const FString&)
{
	using namespace PCGPainterExNoiseTests;

	// Registered for the Painter type and its parent, the vertex value type.
	const FPCGDataTypeIdentifier NoiseType(FPCGExDataTypeInfoNoise3D::AsId());
	for (const FPCGDataTypeBaseId& ToType : { FPCGUtilsDynMeshPainterFactoryDataTypeInfo::AsId(), FPCGUtilsDynMeshVertexValueFactoryDataTypeInfo::AsId() })
	{
		FPCGUtilsConversion Conversion;
		if (TestTrue(TEXT("Noise3D converts into the pin type"), PCGUtilsConversions::FindConversion(NoiseType, ToType, &Conversion)))
		{
			TestTrue(TEXT("Through PainterEx | Noise"), Conversion.SettingsClass == UPCGPainterExNoiseProviderSettings::StaticClass());
		}
		const FPCGDataTypeInfo* Info = FPCGModule::GetConstDataTypeRegistry().GetTypeInfo(ToType);
		TSubclassOf<UPCGSettings> Offered;
		TestTrue(TEXT("The pin type info offers the conversion to the editor"),
			Info && Info->SupportsConversionFrom(NoiseType, FPCGDataTypeIdentifier(ToType), &Offered) && Offered == UPCGPainterExNoiseProviderSettings::StaticClass());
	}

	// Dropping a Perlin noise wire on Paint Vertex Color's Painter pin inserts PainterEx | Noise between them.
	UClass* PerlinNodeClass = FindObject<UClass>(nullptr, TEXT("/Script/PCGExNoise3D.PCGExNoise3DPerlinProviderSettings"));
	if (!TestNotNull(TEXT("The PCGEx Noise : Perlin node exists"), PerlinNodeClass))
	{
		return false;
	}
	UPCGGraph* Graph = NewObject<UPCGGraph>(GetTransientPackage(), NAME_None, RF_Transient);
	UPCGSettings* NoiseSettings = nullptr;
	UPCGNode* NoiseNode = Graph->AddNodeOfType(PerlinNodeClass, NoiseSettings);
	UPCGSettings* ConsumerSettings = nullptr;
	UPCGNode* Consumer = Graph->AddNodeOfType(UPCGDynMeshPaintVertexColorSettings::StaticClass(), ConsumerSettings);
	if (!TestNotNull(TEXT("Noise node added"), NoiseNode) || !TestNotNull(TEXT("Paint Vertex Color added"), Consumer)
		|| !TestTrue(TEXT("The noise node has an output pin"), NoiseNode->GetOutputPins().Num() > 0))
	{
		return false;
	}
	UPCGPin* NoisePin = NoiseNode->GetOutputPins()[0];
	UPCGPin* PainterPin = nullptr;
	for (UPCGPin* Pin : Consumer->GetInputPins())
	{
		if (Pin && Pin->Properties.AllowedTypes == FPCGDataTypeIdentifier(FPCGUtilsDynMeshPainterFactoryDataTypeInfo::AsId()))
		{
			PainterPin = Pin;
		}
	}
	if (!TestNotNull(TEXT("Paint Vertex Color has a Painter pin"), PainterPin))
	{
		return false;
	}
	TestTrue(TEXT("The noise wire offers a conversion node"),
		NoisePin->GetCompatibilityWithOtherPin(PainterPin) == EPCGDataTypeCompatibilityResult::RequireConversion);

	// As UPCGEditorGraphSchema::TryCreateConnectionInternal: upstream types convert To, else downstream types convert From.
	const FPCGDataTypeRegistry& Registry = FPCGModule::GetConstDataTypeRegistry();
	const FPCGDataTypeIdentifier UpstreamTypes = NoisePin->GetCurrentTypesID();
	const FPCGDataTypeIdentifier DownstreamTypes = PainterPin->GetCurrentTypesID();
	TOptional<TArray<UPCGNode*>> Added;
	for (const FPCGDataTypeBaseId& Id : UpstreamTypes.GetIds())
	{
		const FPCGDataTypeInfo* Info = Registry.GetTypeInfo(Id);
		Added = Info ? Info->AddConversionNodesTo(UpstreamTypes, DownstreamTypes, Graph, NoisePin, PainterPin) : TOptional<TArray<UPCGNode*>>();
		if (Added.IsSet())
		{
			break;
		}
	}
	if (!Added.IsSet())
	{
		for (const FPCGDataTypeBaseId& Id : DownstreamTypes.GetIds())
		{
			const FPCGDataTypeInfo* Info = Registry.GetTypeInfo(Id);
			Added = Info ? Info->AddConversionNodesFrom(UpstreamTypes, DownstreamTypes, Graph, NoisePin, PainterPin) : TOptional<TArray<UPCGNode*>>();
			if (Added.IsSet())
			{
				break;
			}
		}
	}
	if (!TestTrue(TEXT("One node is inserted"), Added.IsSet() && Added->Num() == 1 && (*Added)[0]))
	{
		return false;
	}
	UPCGNode* Inserted = (*Added)[0];
	const UPCGPainterExNoiseProviderSettings* PainterEx = Cast<UPCGPainterExNoiseProviderSettings>(Inserted->GetSettings());
	if (!TestNotNull(TEXT("The inserted node is PainterEx | Noise"), PainterEx))
	{
		return false;
	}
	TestTrue(TEXT("The noise goes to its Noises pin"), NoisePinsConnected(NoisePin, Inserted->GetInputPin(PCGPainterExNoisePins::NoisesLabel)));
	TestTrue(TEXT("Its Painter output goes to the Painter pin"), NoisePinsConnected(Inserted->GetOutputPin(PainterEx->GetMainOutputPin()), PainterPin));
	TestTrue(TEXT("The Painter pin has one wire"), PainterPin->EdgeCount() == 1);
	return true;
}

#endif // WITH_AUTOMATION_TESTS && WITH_EDITOR
