// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_EDITOR

#include "Conversions/PCGUtilsConversionRegistry.h"
#include "Core/PCGExClusterFilter.h"
#include "Core/PCGExPointFilter.h"
#include "Data/PCGDynamicMeshData.h"
#include "Data/Registry/PCGDataTypeRegistry.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Elements/Edit/PCGPruneGeometryCollection.h"
#include "Elements/PCGSelectorConversions.h"
#include "Elements/PCGVoxelPattern.h"
#include "Elements/Selections/PCGBuildDynMeshSelection.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "GeometryScript/GeometryScriptSelectionTypes.h"
#include "Metadata/PCGAttributePropertySelector.h"
#include "PCGCommon.h"
#include "PCGContext.h"
#include "PCGEdge.h"
#include "PCGGraph.h"
#include "PCGModule.h"
#include "PCGNode.h"
#include "PCGParamData.h"
#include "PCGPin.h"
#include "Points/PCGUtilsElementPoints.h"
#include "Selections/GeometrySelection.h"
#include "Selectors/PCGSelectorExByFilters.h"
#include "Selectors/PCGUtilsPointSelector.h"
#include "Selectors/PCGUtilsPointSelectorWrappers.h"
#include "Selectors/PCGVoxelSelector.h"
#include "UDynamicMesh.h"
#include "UObject/Package.h"
#include "Voxel/PCGVoxelGrid.h"

/*
 * SelectorEx | By Filters: PCGEx filters as a selector of every domain, and the automatic insertion of the node when
 * a filter is wired onto a selector pin. Not yet compiled (written 2026-12-01 while this plugin could not be built in
 * the scratch host); see the interop README.
 */
namespace PCGSelectorExByFiltersTests
{
	constexpr EAutomationTestFlags SelectorExTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	struct FSelectorExDomainCase
	{
		const TCHAR* Name;
		FPCGDataTypeBaseId TargetType;
		TSubclassOf<UPCGSettings> ConverterClass;
		TSubclassOf<UPCGSettings> ConsumerClass;
	};

	TArray<FSelectorExDomainCase> SelectorExDomainCases()
	{
		return {
			{ TEXT("Voxel"), FPCGVoxelSelectorDataTypeInfo::AsId(), UPCGSelectorToVoxelSettings::StaticClass(), UPCGVoxelPatternSettings::StaticClass() },
			{ TEXT("DynMesh"), FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId(), UPCGSelectorToDynMeshSettings::StaticClass(), UPCGBuildDynMeshSelectionSettings::StaticClass() },
			{ TEXT("GC"), FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(), UPCGSelectorToGCSettings::StaticClass(), UPCGPruneGeometryCollectionSettings::StaticClass() },
		};
	}

	/**
	 * A PCGEx Numeric Compare filter, $Position.X <Comparison> Threshold, configured through reflection (the factory
	 * class is not exported). Operand B is the shorthand Config.OperandBValue; see PCGSelectExByFiltersTests.cpp for
	 * why the deprecated fields must not be used.
	 */
	const UPCGExPointFilterFactoryData* MakePositionXCompare(const TCHAR* Comparison, double Threshold)
	{
		UClass* Class = FindObject<UClass>(nullptr, TEXT("/Script/PCGExFilters.PCGExNumericCompareFilterFactory"));
		if (!Class)
		{
			return nullptr;
		}
		UPCGExPointFilterFactoryData* Factory = NewObject<UPCGExPointFilterFactoryData>(GetTransientPackage(), Class);
		const FStructProperty* ConfigProperty = FindFProperty<FStructProperty>(Class, TEXT("Config"));
		if (!ConfigProperty)
		{
			return nullptr;
		}
		void* Config = ConfigProperty->ContainerPtrToValuePtr<void>(Factory);
		const UScriptStruct* ConfigStruct = ConfigProperty->Struct;
		const FStructProperty* OperandAProperty = FindFProperty<FStructProperty>(ConfigStruct, TEXT("OperandA"));
		const FProperty* ComparisonProperty = FindFProperty<FProperty>(ConfigStruct, TEXT("Comparison"));
		const FStructProperty* OperandBProperty = FindFProperty<FStructProperty>(ConfigStruct, TEXT("OperandBValue"));
		if (!OperandAProperty || !ComparisonProperty || !OperandBProperty)
		{
			return nullptr;
		}
		void* OperandBValue = OperandBProperty->ContainerPtrToValuePtr<void>(Config);
		const FProperty* InputProperty = FindFProperty<FProperty>(OperandBProperty->Struct, TEXT("Input"));
		const FProperty* ConstantProperty = FindFProperty<FProperty>(OperandBProperty->Struct, TEXT("Constant"));
		if (!InputProperty || !ConstantProperty)
		{
			return nullptr;
		}
		OperandAProperty->ContainerPtrToValuePtr<FPCGAttributePropertyInputSelector>(Config)->Update(TEXT("$Position.X"));
		ComparisonProperty->ImportText_InContainer(Comparison, Config, Factory, PPF_None);
		InputProperty->ImportText_InContainer(TEXT("Constant"), OperandBValue, Factory, PPF_None);
		ConstantProperty->ImportText_InContainer(*FString::SanitizeFloat(Threshold), OperandBValue, Factory, PPF_None);
		return Factory;
	}

	UPCGUtilsExFilterPointSelectorData* MakeFilterSelector(const UPCGExPointFilterFactoryData* Filter)
	{
		UPCGUtilsExFilterPointSelectorData* Selector = NewObject<UPCGUtilsExFilterPointSelectorData>();
		Selector->Filters.Add(Filter);
		Selector->AddDataDependency(Filter);
		return Selector;
	}

	/** A strip along +X: columns at x = 25, 35, ..., 85 and y = 0, 10. */
	UPCGDynamicMeshData* MakeSelectorExStrip()
	{
		UE::Geometry::FDynamicMesh3 Mesh;
		for (int32 Column = 0; Column <= 6; ++Column)
		{
			Mesh.AppendVertex(FVector3d(25.0 + Column * 10.0, 0.0, 0.0));
			Mesh.AppendVertex(FVector3d(25.0 + Column * 10.0, 10.0, 0.0));
		}
		for (int32 Column = 0; Column < 6; ++Column)
		{
			const int32 A = Column * 2, B = A + 1, C = A + 2, D = A + 3;
			Mesh.AppendTriangle(A, C, D);
			Mesh.AppendTriangle(A, D, B);
		}
		UPCGDynamicMeshData* Data = NewObject<UPCGDynamicMeshData>();
		Data->Initialize(MoveTemp(Mesh));
		return Data;
	}

	UPCGPin* FindSelectorExInputPinOfType(UPCGNode* Node, const FPCGDataTypeBaseId& Type)
	{
		for (UPCGPin* Pin : Node->GetInputPins())
		{
			if (Pin && Pin->Properties.AllowedTypes == FPCGDataTypeIdentifier(Type))
			{
				return Pin;
			}
		}
		return nullptr;
	}

	bool SelectorExPinsConnected(const UPCGPin* From, const UPCGPin* To)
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

	/** Runs the node's element to completion with Inputs on its Filters pin, and returns its outputs. */
	TArray<FPCGTaggedData> RunSelectorEx(UPCGSelectorExByFiltersSettings* Settings, const TArray<const UPCGData*>& Filters)
	{
		FPCGDataCollection Input;
		for (const UPCGData* Filter : Filters)
		{
			FPCGTaggedData& Tagged = Input.TaggedData.Emplace_GetRef();
			Tagged.Pin = PCGSelectorExByFiltersPins::FiltersLabel;
			Tagged.Data = Filter;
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
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGSelectorExByFiltersConversionsTest,
	"PCGUtils.PCGExInterop.SelectorExByFilters.Conversions",
	PCGSelectorExByFiltersTests::SelectorExTestFlags)

bool FPCGSelectorExByFiltersConversionsTest::RunTest(const FString&)
{
	using namespace PCGSelectorExByFiltersTests;

	const FPCGDataTypeRegistry& Registry = FPCGModule::GetConstDataTypeRegistry();
	const FPCGDataTypeBaseId Offered[] = { FPCGExDataTypeInfoFilterPoint::AsId(), FPCGExDataTypeInfoFilter::AsId(), FPCGExDataTypeInfoFilterCollection::AsId() };
	const FPCGDataTypeBaseId Refused[] = { FPCGExDataTypeInfoFilterVtx::AsId(), FPCGExDataTypeInfoFilterEdge::AsId() };

	const FPCGDataTypeBaseId SelectorType = FPCGUtilsSelectorDataTypeInfo::AsId();

	// Onto a Selector pin: one conversion, this node.
	for (const FPCGDataTypeBaseId& Filter : Offered)
	{
		FPCGUtilsConversion Conversion;
		const bool bFound = PCGUtilsConversions::FindConversion(FPCGDataTypeIdentifier(Filter), SelectorType, &Conversion);
		if (TestTrue(*FString::Printf(TEXT("Selector: %s converts (registered at module startup)"), *Filter.ToString()), bFound))
		{
			TestTrue(*FString::Printf(TEXT("Selector: %s converts through SelectorEx | By Filters"), *Filter.ToString()),
				Conversion.SettingsClass == UPCGSelectorExByFiltersSettings::StaticClass());
		}
		TestTrue(*FString::Printf(TEXT("Selector: PCG offers a conversion node for %s"), *Filter.ToString()),
			Registry.IsCompatible(FPCGDataTypeIdentifier(Filter), FPCGDataTypeIdentifier(SelectorType)) == EPCGDataTypeCompatibilityResult::RequireConversion);
	}
	for (const FPCGDataTypeBaseId& Filter : Refused)
	{
		TestFalse(*FString::Printf(TEXT("Selector: cluster filter %s is not offered a conversion"), *Filter.ToString()),
			PCGUtilsConversions::HasConversion(FPCGDataTypeIdentifier(Filter), SelectorType));
	}

	// Onto a domain's selector pin: two conversions, this node then the domain's Selector | To node.
	for (const FSelectorExDomainCase& Case : SelectorExDomainCases())
	{
		for (const FPCGDataTypeBaseId& Filter : Offered)
		{
			TArray<FPCGUtilsConversion> Chain;
			const bool bFound = PCGUtilsConversions::FindConversionChain(FPCGDataTypeIdentifier(Filter), Case.TargetType, Chain);
			if (TestTrue(*FString::Printf(TEXT("%s: %s converts in two steps"), Case.Name, *Filter.ToString()), bFound && Chain.Num() == 2))
			{
				TestTrue(*FString::Printf(TEXT("%s: %s goes through SelectorEx | By Filters first"), Case.Name, *Filter.ToString()),
					Chain[0].SettingsClass == UPCGSelectorExByFiltersSettings::StaticClass());
				TestTrue(*FString::Printf(TEXT("%s: %s then through the domain's Selector | To node"), Case.Name, *Filter.ToString()),
					Chain[1].SettingsClass == Case.ConverterClass);
			}
			TestTrue(*FString::Printf(TEXT("%s: PCG offers a conversion node for %s"), Case.Name, *Filter.ToString()),
				Registry.IsCompatible(FPCGDataTypeIdentifier(Filter), FPCGDataTypeIdentifier(Case.TargetType)) == EPCGDataTypeCompatibilityResult::RequireConversion);
		}
		for (const FPCGDataTypeBaseId& Filter : Refused)
		{
			TestFalse(*FString::Printf(TEXT("%s: cluster filter %s is not offered a conversion"), Case.Name, *Filter.ToString()),
				PCGUtilsConversions::HasConversion(FPCGDataTypeIdentifier(Filter), Case.TargetType));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGSelectorExByFiltersAutoInsertTest,
	"PCGUtils.PCGExInterop.SelectorExByFilters.AutoInsert",
	PCGSelectorExByFiltersTests::SelectorExTestFlags)

bool FPCGSelectorExByFiltersAutoInsertTest::RunTest(const FString&)
{
	using namespace PCGSelectorExByFiltersTests;

	const FPCGDataTypeRegistry& Registry = FPCGModule::GetConstDataTypeRegistry();
	UClass* CompareNodeClass = FindObject<UClass>(nullptr, TEXT("/Script/PCGExFilters.PCGExNumericCompareFilterProviderSettings"));
	if (!TestNotNull(TEXT("The PCGEx Filter : Numeric Compare node exists"), CompareNodeClass))
	{
		return false;
	}

	for (const FSelectorExDomainCase& Case : SelectorExDomainCases())
	{
		UPCGGraph* Graph = NewObject<UPCGGraph>(GetTransientPackage(), NAME_None, RF_Transient);
		UPCGSettings* FilterSettings = nullptr;
		UPCGNode* FilterNode = Graph->AddNodeOfType(CompareNodeClass, FilterSettings);
		UPCGSettings* ConsumerSettings = nullptr;
		UPCGNode* Consumer = Graph->AddNodeOfType(Case.ConsumerClass, ConsumerSettings);
		if (!TestNotNull(*FString::Printf(TEXT("%s: filter node added"), Case.Name), FilterNode) || !TestNotNull(*FString::Printf(TEXT("%s: consumer added"), Case.Name), Consumer)
			|| !TestTrue(*FString::Printf(TEXT("%s: the filter node has an output pin"), Case.Name), FilterNode->GetOutputPins().Num() > 0))
		{
			continue;
		}
		UPCGPin* FilterPin = FilterNode->GetOutputPins()[0];
		UPCGPin* SelectorPin = FindSelectorExInputPinOfType(Consumer, Case.TargetType);
		if (!TestNotNull(*FString::Printf(TEXT("%s: the consumer has a pin of the selector type"), Case.Name), SelectorPin))
		{
			continue;
		}
		TestTrue(*FString::Printf(TEXT("%s: the filter wire offers a conversion node"), Case.Name),
			FilterPin->GetCompatibilityWithOtherPin(SelectorPin) == EPCGDataTypeCompatibilityResult::RequireConversion);

		// As UPCGEditorGraphSchema::TryCreateConnectionInternal: upstream types convert To, else downstream types convert From.
		const FPCGDataTypeIdentifier UpstreamTypes = FilterPin->GetCurrentTypesID();
		const FPCGDataTypeIdentifier DownstreamTypes = SelectorPin->GetCurrentTypesID();
		TOptional<TArray<UPCGNode*>> Added;
		for (const FPCGDataTypeBaseId& Id : UpstreamTypes.GetIds())
		{
			const FPCGDataTypeInfo* Info = Registry.GetTypeInfo(Id);
			Added = Info ? Info->AddConversionNodesTo(UpstreamTypes, DownstreamTypes, Graph, FilterPin, SelectorPin) : TOptional<TArray<UPCGNode*>>();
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
				Added = Info ? Info->AddConversionNodesFrom(UpstreamTypes, DownstreamTypes, Graph, FilterPin, SelectorPin) : TOptional<TArray<UPCGNode*>>();
				if (Added.IsSet())
				{
					break;
				}
			}
		}
		if (!TestTrue(*FString::Printf(TEXT("%s: two nodes are inserted"), Case.Name), Added.IsSet() && Added->Num() == 2 && (*Added)[0] && (*Added)[1]))
		{
			continue;
		}
		UPCGNode* Inserted = (*Added)[0];
		UPCGNode* Converter = (*Added)[1];
		const UPCGSelectorExByFiltersSettings* SelectorEx = Cast<UPCGSelectorExByFiltersSettings>(Inserted->GetSettings());
		if (!TestNotNull(*FString::Printf(TEXT("%s: the first inserted node is SelectorEx | By Filters"), Case.Name), SelectorEx))
		{
			continue;
		}
		TestTrue(*FString::Printf(TEXT("%s: the second is the domain's Selector | To node"), Case.Name),
			Converter->GetSettings() && Converter->GetSettings()->GetClass() == Case.ConverterClass.Get());
		TestTrue(*FString::Printf(TEXT("%s: the filter goes to its Filters pin"), Case.Name),
			SelectorExPinsConnected(FilterPin, Inserted->GetInputPin(PCGSelectorExByFiltersPins::FiltersLabel)));
		const UPCGPin* Output = Inserted->GetOutputPin(SelectorEx->GetMainOutputPin());
		if (TestNotNull(*FString::Printf(TEXT("%s: SelectorEx | By Filters has its Selector output"), Case.Name), Output))
		{
			TestTrue(*FString::Printf(TEXT("%s: of the Selector type"), Case.Name), Output->Properties.AllowedTypes == FPCGDataTypeIdentifier(FPCGUtilsSelectorDataTypeInfo::AsId()));
			TestTrue(*FString::Printf(TEXT("%s: wired to the Selector | To node"), Case.Name),
				SelectorExPinsConnected(Output, Converter->GetInputPin(PCGUtilsSelectorPins::SelectorLabel)));
		}
		TestTrue(*FString::Printf(TEXT("%s: the Selector | To node is wired to the selector pin"), Case.Name),
			Converter->GetOutputPins().Num() > 0 && SelectorExPinsConnected(Converter->GetOutputPins()[0], SelectorPin));
		TestTrue(*FString::Printf(TEXT("%s: the selector pin has one wire"), Case.Name), SelectorPin->EdgeCount() == 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGSelectorExByFiltersSelectsTest,
	"PCGUtils.PCGExInterop.SelectorExByFilters.Selects",
	PCGSelectorExByFiltersTests::SelectorExTestFlags)

bool FPCGSelectorExByFiltersSelectsTest::RunTest(const FString&)
{
	using namespace PCGSelectorExByFiltersTests;

	const UPCGExPointFilterFactoryData* XAbove50 = MakePositionXCompare(TEXT("StrictlyGreater"), 50.0);
	if (!TestNotNull(TEXT("The PCGEx filter can be made"), XAbove50))
	{
		return false;
	}
	const UPCGUtilsExFilterPointSelectorData* Selector = MakeFilterSelector(XAbove50);

	// Plain points, as any domain hands them over.
	{
		FPCGUtilsElementPoints Points;
		for (int32 Index = 0; Index <= 6; ++Index)
		{
			Points.BeginElement(Index);
			Points.AddPoint(FVector(25.0 + Index * 10.0, 0.0, 0.0));
		}
		TBitArray<> Mask;
		if (TestTrue(TEXT("Points: evaluates"), PCGUtilsPointSelectors::SelectElements(Selector, Points, nullptr, Mask)))
		{
			FString Selected;
			for (int32 Index = 0; Index < Mask.Num(); ++Index)
			{
				Selected += Mask[Index] ? TEXT("1") : TEXT("0");
			}
			TestEqual(TEXT("Points: $Position.X > 50 selects x = 55 to 85"), Selected, FString(TEXT("0001111")));
		}
	}

	// DynMesh: vertices (no target actor without a context, so the mesh is read as world space).
	{
		const UPCGDynamicMeshData* Strip = MakeSelectorExStrip();
		UPCGUtilsDynMeshPointSelectorData* Wrapper = NewObject<UPCGUtilsDynMeshPointSelectorData>();
		Wrapper->PointSelector = Selector;
		FPCGUtilsDynMeshSelectionDomain Domain;
		Domain.ElementType = UE::Geometry::EGeometryElementType::Vertex;
		const UE::Geometry::FDynamicMesh3& Mesh = *Strip->GetDynamicMesh()->GetMeshPtr();
		const FPCGUtilsDynMeshSelectionEvaluationContext Evaluation(Strip, Mesh, Domain);
		UE::Geometry::FGeometrySelection Result;
		if (TestTrue(TEXT("DynMesh: evaluates"), PCGUtilsDynMeshSelectionFactories::EvaluateFactory(Wrapper, Evaluation, nullptr, Result)))
		{
			FGeometryScriptMeshSelection ScriptSelection;
			ScriptSelection.SetSelection(MoveTemp(Result));
			TArray<int32> IDs;
			ScriptSelection.ConvertToMeshIndexArray(Mesh, IDs, EGeometryScriptIndexType::Vertex);
			int32 Wrong = 0;
			for (const int32 ID : IDs)
			{
				Wrong += Mesh.GetVertex(ID).X > 50.0 ? 0 : 1;
			}
			TestEqual(TEXT("DynMesh: the 8 vertices with x > 50 are selected"), IDs.Num(), 8);
			TestEqual(TEXT("DynMesh: and none with x <= 50"), Wrong, 0);
		}
	}

	// Voxel: a row of cells 100 across, centred at x = 0, 100, ..., 600. Empty cells are asked about one at a time.
	{
		TArray<FIntVector> Row;
		for (int32 X = 0; X <= 6; ++X)
		{
			Row.Add(FIntVector(X, 0, 0));
		}
		FPCGVoxelGrid Grid;
		Grid.PointFirst = Row;
		Grid.PointSpan.Init(FIntVector(1), Row.Num());
		Grid.PointUsed.Init(true, Row.Num());
		Grid.BuildCells();

		UPCGVoxelPointSelectorData* Wrapper = NewObject<UPCGVoxelPointSelectorData>();
		Wrapper->PointSelector = MakeFilterSelector(MakePositionXCompare(TEXT("StrictlyGreater"), 250.0));
		const TSharedPtr<FPCGVoxelSelectorOperation> Operation = Wrapper->CreateOperation(nullptr, Grid);
		if (TestTrue(TEXT("Voxel: prepares against the grid"), Operation.IsValid()))
		{
			TestFalse(TEXT("Voxel: cell 2 (x = 200) is not selected"), Operation->Test(FIntVector(2, 0, 0)));
			TestTrue(TEXT("Voxel: cell 3 (x = 300) is selected"), Operation->Test(FIntVector(3, 0, 0)));
			TestTrue(TEXT("Voxel: an empty cell at x = 1000 is selected"), Operation->Test(FIntVector(10, 0, 0)));
			TestFalse(TEXT("Voxel: an empty cell at x = -500 is not"), Operation->Test(FIntVector(-5, 0, 0)));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGSelectorExByFiltersNodeTest,
	"PCGUtils.PCGExInterop.SelectorExByFilters.Node",
	PCGSelectorExByFiltersTests::SelectorExTestFlags)

bool FPCGSelectorExByFiltersNodeTest::RunTest(const FString&)
{
	using namespace PCGSelectorExByFiltersTests;

	const UPCGExPointFilterFactoryData* Filter = MakePositionXCompare(TEXT("StrictlyGreater"), 50.0);
	if (!TestNotNull(TEXT("The PCGEx filter can be made"), Filter))
	{
		return false;
	}

	// Pins: one, the filters, required.
	{
		UPCGSelectorExByFiltersSettings* Settings = NewObject<UPCGSelectorExByFiltersSettings>();
		TArray<FPCGPinProperties> DataPins;
		for (const FPCGPinProperties& Pin : Settings->AllInputPinProperties())
		{
			if (Pin.Label == PCGSelectorExByFiltersPins::FiltersLabel)
			{
				DataPins.Add(Pin);
			}
		}
		if (TestEqual(TEXT("The Filters pin is there once"), DataPins.Num(), 1))
		{
			TestTrue(TEXT("It takes PCGEx filters"), DataPins[0].AllowedTypes == FPCGDataTypeIdentifier(FPCGExDataTypeInfoFilter::AsId()));
			TestTrue(TEXT("It is required"), DataPins[0].IsRequiredPin());
		}
	}

	// Drawn compact with the conversion arrow, like the Selector | To node it is chained with.
	{
		const UPCGSelectorExByFiltersSettings* Defaults = GetDefault<UPCGSelectorExByFiltersSettings>();
		TestTrue(TEXT("SelectorEx | By Filters is drawn compact"), Defaults->ShouldDrawNodeCompact());
		FName Icon;
		TestTrue(TEXT("It has a compact icon"), Defaults->GetCompactNodeIcon(Icon));
		TestEqual(TEXT("The conversion arrow"), Icon, PCGNodeConstants::Icons::CompactNodeConvert);
	}

	// The node emits a Selector: the filter selector itself, on the Selector pin.
	{
		UPCGSelectorExByFiltersSettings* Settings = NewObject<UPCGSelectorExByFiltersSettings>();
		Settings->bInvert = true;
		const TArray<FPCGTaggedData> Outputs = RunSelectorEx(Settings, { Filter });
		const UPCGUtilsExFilterPointSelectorData* FilterSelector = nullptr;
		for (const FPCGTaggedData& Output : Outputs)
		{
			if (const UPCGUtilsExFilterPointSelectorData* Each = Cast<UPCGUtilsExFilterPointSelectorData>(Output.Data))
			{
				FilterSelector = Each;
				TestEqual(TEXT("On the Selector pin"), Output.Pin, PCGUtilsSelectorPins::SelectorLabel);
			}
		}
		if (TestNotNull(TEXT("The node emits the filter selector"), FilterSelector))
		{
			TestEqual(TEXT("With the one filter"), FilterSelector->Filters.Num(), 1);
			TestTrue(TEXT("Of the Selector type"), FilterSelector->GetDataTypeId() == FPCGUtilsSelectorDataTypeInfo::AsId());
			TestTrue(TEXT("Carrying Invert"), FilterSelector->bInvert);
		}
		const TArray<FPCGPinProperties> OutputPins = Settings->AllOutputPinProperties();
		TestTrue(TEXT("Its output pin is a Selector pin"),
			OutputPins.Num() > 0 && OutputPins[0].AllowedTypes == FPCGDataTypeIdentifier(FPCGUtilsSelectorDataTypeInfo::AsId()));
	}

	// Something that is not a filter is refused, naming the input.
	{
		UPCGSelectorExByFiltersSettings* Settings = NewObject<UPCGSelectorExByFiltersSettings>();
		AddExpectedError(TEXT("Filters input 1 is PCGParamData; expected a PCGEx filter"), EAutomationExpectedErrorFlags::Contains, 1, false);
		TestEqual(TEXT("A non-filter input: nothing is emitted"), RunSelectorEx(Settings, { Filter, NewObject<UPCGParamData>() }).Num(), 0);
	}

	// A cluster filter is refused with its own error, naming the input and its type.
	if (UClass* VtxFilterClass = FindObject<UClass>(nullptr, TEXT("/Script/PCGExElementsClusters.PCGExNodeAdjacencyFilterFactory")))
	{
		const UPCGData* VtxFilter = NewObject<UPCGData>(GetTransientPackage(), VtxFilterClass);
		UPCGSelectorExByFiltersSettings* Settings = NewObject<UPCGSelectorExByFiltersSettings>();
		AddExpectedError(TEXT("Filters input 0 (PCGExNodeAdjacencyFilterFactory) is a filter of type"), EAutomationExpectedErrorFlags::Contains, 1, false);
		TestEqual(TEXT("A cluster filter: nothing is emitted"), RunSelectorEx(Settings, { VtxFilter }).Num(), 0);
	}
	else
	{
		AddWarning(TEXT("PCGExNodeAdjacencyFilterFactory is not loaded; the cluster filter refusal was not checked."));
	}
	return true;
}

#endif // WITH_AUTOMATION_TESTS && WITH_EDITOR
