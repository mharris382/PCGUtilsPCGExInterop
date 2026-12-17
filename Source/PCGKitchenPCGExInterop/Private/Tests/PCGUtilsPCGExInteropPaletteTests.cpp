// Copyright Max Harris

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "PCGSettings.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

/**
 * The interop half of the PCGUtils context-menu naming contract.
 *
 * PCGUtils.Palette.SearchContract (in PCGUtilsFracture) covers the PCGUtils plugin's own modules and cannot
 * see this one: it lives in a sibling plugin that PCGUtils must not depend on. The search model below is the
 * same deliberate reimplementation of FEdGraphSchemaAction::UpdateSearchText and
 * SGraphActionMenu::GenerateFilteredItems - each field split on spaces, lowercased and concatenated with NO
 * separator, and every space-separated search term required as a substring - so the two tests agree on what
 * "findable" means.
 *
 * The plugin is a bridge, so its palette is small and closed: the three families below and nothing else. A node
 * that needs only one of PCGUtils and PCGEx does not belong here; extend this test only for a node that needs both.
 */
namespace PCGUtilsPCGExInteropPalette
{
	struct FEntry
	{
		FString Label;
		FString SearchText;
		FString ClassName;
		FString Category;
		FString Subtitle;
	};

	FString MakeSearchText(const FString& Label, const FString& Keywords, const FString& Category)
	{
		FString Out;
		for (const FString& Part : {Label, Keywords, Category})
		{
			TArray<FString> Words;
			Part.ParseIntoArray(Words, TEXT(" "), true);
			for (const FString& Word : Words)
			{
				Out += Word.ToLower();
			}
			// The engine separates the three fields, so a term can never straddle field boundaries.
			Out += TEXT("\n");
		}
		return Out;
	}

	bool Matches(const FString& SearchText, const FString& Filter)
	{
		TArray<FString> Terms;
		Filter.ToLower().ParseIntoArray(Terms, TEXT(" "), true);
		for (const FString& Term : Terms)
		{
			if (!SearchText.Contains(Term, ESearchCase::CaseSensitive))
			{
				return false;
			}
		}
		return true;
	}

	TArray<FEntry> CollectEntries()
	{
		static const FString Package = TEXT("/Script/PCGKitchenPCGExInterop");

		TArray<FEntry> Entries;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Class = *It;
			if (!Class->IsChildOf(UPCGSettings::StaticClass()) ||
				Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_Hidden))
			{
				continue;
			}

			if (Class->GetOutermost()->GetName() != Package)
			{
				continue;
			}

			const UPCGSettings* Settings = Class->GetDefaultObject<UPCGSettings>();
			if (!Settings || !Settings->bExposeToLibrary)
			{
				continue;
			}

			const FString Keywords = Class->GetMetaData(TEXT("Keywords"));
			const FString Category = StaticEnum<EPCGSettingsType>()
				->GetDisplayNameTextByValue(static_cast<int64>(Settings->GetType())).ToString();
			const FString Subtitle = Settings->GetAdditionalTitleInformation();

			const TArray<FPCGPreConfiguredSettingsInfo> Presets = Settings->GetPreconfiguredInfo();
			if (Presets.IsEmpty() || !Settings->OnlyExposePreconfiguredSettings())
			{
				const FString Label = Settings->GetDefaultNodeTitle().ToString();
				Entries.Add({Label, MakeSearchText(Label, Keywords, Category), Class->GetName(), Category, Subtitle});
			}
			for (const FPCGPreConfiguredSettingsInfo& Preset : Presets)
			{
				const FString Label = Preset.Label.ToString();
				const FString PresetKeywords = Keywords + TEXT(" ") + Preset.SearchHints.ToString();
				Entries.Add({Label, MakeSearchText(Label, PresetKeywords, Category), Class->GetName(), Category, Subtitle});
			}
		}
		return Entries;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGUtilsPCGExInteropPaletteTest,
	"PCGUtils.Palette.PCGExInterop",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FPCGUtilsPCGExInteropPaletteTest::RunTest(const FString&)
{
	using namespace PCGUtilsPCGExInteropPalette;

	const TArray<FEntry> Entries = CollectEntries();
	if (!TestTrue(TEXT("The interop palette contract found entries to check"), Entries.Num() > 0))
	{
		return false;
	}

	// The category of a PCGUtils Painter, found by name: Painter | Blend.
	const UClass* PainterBlendClass = FindObject<UClass>(nullptr, TEXT("/Script/PCGKitchenPainter.PCGDynMeshPainterMathProviderSettings"));
	if (!TestNotNull(TEXT("The PCGUtils Painter | Blend class is loaded"), PainterBlendClass))
	{
		return false;
	}
	const FString PainterCategory = StaticEnum<EPCGSettingsType>()->GetDisplayNameTextByValue(
		static_cast<int64>(PainterBlendClass->GetDefaultObject<UPCGSettings>()->GetType())).ToString();

	for (const FEntry& Entry : Entries)
	{
		const FString Where = FString::Printf(TEXT("%s (%s)"), *Entry.Label, *Entry.ClassName);
		TestFalse(*FString::Printf(TEXT("%s subtitle is not a qualified enum value"), *Where), Entry.Subtitle.Contains(TEXT("::")));

		// PCGEx tensors ("PCGEx | Tensor : ..."), which must read exactly like native PCGEx tensors and sit in the
		// same menu category as Tensor : Constant, so they are listed beside them and plug into any tensor pin.
		if (Entry.Label.StartsWith(TEXT("PCGEx | Tensor : ")))
		{
			const UClass* ConstantTensorClass = FindObject<UClass>(nullptr, TEXT("/Script/PCGExElementsTensors.PCGExCreateTensorConstantSettings"));
			if (TestNotNull(TEXT("The PCGEx Tensor : Constant class is loaded"), ConstantTensorClass))
			{
				TestEqual(*FString::Printf(TEXT("%s shares the PCGEx tensor menu category"), *Where), Entry.Category,
					StaticEnum<EPCGSettingsType>()->GetDisplayNameTextByValue(
						static_cast<int64>(ConstantTensorClass->GetDefaultObject<UPCGSettings>()->GetType())).ToString());
			}
			TestTrue(*FString::Printf(TEXT("'Tensor' finds %s"), *Where), Matches(Entry.SearchText, TEXT("Tensor")));
			TestTrue(*FString::Printf(TEXT("'PCGEx' finds %s"), *Where), Matches(Entry.SearchText, TEXT("PCGEx")));
			continue;
		}

		// SelectorEx |, the PCGEx twin of PCGUtils' domain-agnostic Selector |. In the palette once: the domain is
		// chosen by the Selector | To node the editor inserts.
		if (Entry.Label.StartsWith(TEXT("SelectorEx | ")))
		{
			const FString Name = Entry.Label.RightChop(FString(TEXT("SelectorEx | ")).Len());
			TestFalse(*FString::Printf(TEXT("%s has no per-domain suffix"), *Where), Name.Contains(TEXT("(")));
			TestFalse(*FString::Printf(TEXT("%s name omits select/selection/selector"), *Where), Name.ToLower().Contains(TEXT("select")));
			TestTrue(*FString::Printf(TEXT("'Selector' finds %s"), *Where), Matches(Entry.SearchText, TEXT("Selector")));
			TestTrue(*FString::Printf(TEXT("'PCGEx' finds %s"), *Where), Matches(Entry.SearchText, TEXT("PCGEx")));
			TestTrue(*FString::Printf(TEXT("'Filter' finds %s"), *Where), Matches(Entry.SearchText, TEXT("Filter")));
			continue;
		}

		// PainterEx |, the PCGEx twin of PCGUtils' Painters, listed beside Painter | Blend.
		if (Entry.Label.StartsWith(TEXT("PainterEx | ")))
		{
			const FString Name = Entry.Label.RightChop(FString(TEXT("PainterEx | ")).Len()).ToLower();
			TestEqual(*FString::Printf(TEXT("%s shares the PCGUtils Painter menu category"), *Where), Entry.Category, PainterCategory);
			TestFalse(*FString::Printf(TEXT("%s name omits Painter"), *Where), Name.Contains(TEXT("painter")));
			TestTrue(*FString::Printf(TEXT("'Painter' finds %s"), *Where), Matches(Entry.SearchText, TEXT("Painter")));
			TestTrue(*FString::Printf(TEXT("'DynMesh' finds %s"), *Where), Matches(Entry.SearchText, TEXT("DynMesh")));
			TestTrue(*FString::Printf(TEXT("'PCGEx' finds %s"), *Where), Matches(Entry.SearchText, TEXT("PCGEx")));
			TestTrue(*FString::Printf(TEXT("'Noise' finds %s"), *Where), Matches(Entry.SearchText, TEXT("Noise")));
			continue;
		}

		AddError(FString::Printf(TEXT("%s is in none of the bridge families (PCGEx | Tensor :, SelectorEx |, PainterEx |). "
			"A node that needs only one of PCGUtils and PCGEx belongs in that plugin, not in the interop plugin."), *Where));
	}

	for (const TCHAR* Label : { TEXT("SelectorEx | By Filters"), TEXT("PainterEx | Noise"), TEXT("PCGEx | Tensor : Voxel Air Flow") })
	{
		TestEqual(*FString::Printf(TEXT("%s is exposed, once"), Label), Entries.FilterByPredicate([Label](const FEntry& Entry)
		{
			return Entry.Label == Label;
		}).Num(), 1);
	}
	TestEqual(TEXT("The interop palette has exactly those three entries"), Entries.Num(), 3);
	return true;
}

#endif
