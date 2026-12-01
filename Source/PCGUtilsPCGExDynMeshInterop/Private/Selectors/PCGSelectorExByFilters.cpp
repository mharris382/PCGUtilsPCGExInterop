// Copyright Max Harris

#include "Selectors/PCGSelectorExByFilters.h"

#include "Conversions/PCGUtilsConversionRegistry.h"
#include "Core/PCGExPointFilter.h"
#include "Data/PCGBasePointData.h"
#include "Factories/PCGUtilsDynMeshSelectionFactory.h"
#include "Factories/PCGUtilsGeometryCollectionSelectionFactory.h"
#include "Filters/PCGUtilsExFilterRunner.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Points/PCGUtilsElementPoints.h"
#include "Selectors/PCGVoxelSelector.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGSelectorExByFilters"

namespace PCGSelectorExByFiltersPrivate
{
	FText SelectorExByFiltersTitle()
	{
		return LOCTEXT("Title", "SelectorEx | By Filters");
	}

	class FExFilterPointSelectorOperation final : public FPCGUtilsPointSelectorOperation
	{
	public:
		explicit FExFilterPointSelectorOperation(const UPCGUtilsExFilterPointSelectorData* InData)
			: Data(InData)
		{
		}

		virtual bool Select(const FPCGUtilsElementPoints& Points, FPCGContext* Context, TBitArray<>& OutMask) const override
		{
			OutMask.Init(false, Points.NumPoints());
			if (Points.NumPoints() == 0)
			{
				return true;
			}

			// The domain's points as real point data: made once per set and kept by it, so it outlives the run.
			const UPCGBasePointData* PointData = Points.GetOrBuildPointData(Context);
			if (!PointData)
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoPointData",
					"{0}: could not make point data for the {1} points that stand for the elements."),
					SelectorExByFiltersTitle(), FText::AsNumber(Points.NumPoints())), Context);
				return false;
			}
			if (PointData->GetNumPoints() != Points.NumPoints())
			{
				PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("PointDataCount",
					"{0}: the point data made for the elements has {1} point(s); expected {2}, one per point."),
					SelectorExByFiltersTitle(), FText::AsNumber(PointData->GetNumPoints()), FText::AsNumber(Points.NumPoints())), Context);
				return false;
			}

			TArray<int8> Results;
			if (!PCGUtilsExFilterRunner::TestPoints(Context, Data->Filters, PointData, SelectorExByFiltersTitle(), Results))
			{
				return false;
			}
			for (int32 Index = 0; Index < Results.Num(); ++Index)
			{
				OutMask[Index] = Results[Index] != 0;
			}
			return true;
		}

	private:
		TObjectPtr<const UPCGUtilsExFilterPointSelectorData> Data;
	};

	/** The registry handles RegisterConversions made, for UnregisterConversions. Game thread only. */
	TArray<FPCGUtilsConversionHandle>& SelectorExConversionHandles()
	{
		static TArray<FPCGUtilsConversionHandle> Handles;
		return Handles;
	}
}

TSharedPtr<const FPCGUtilsPointSelectorOperation> UPCGUtilsExFilterPointSelectorData::CreateOperation(FPCGContext* Context) const
{
	return MakeShared<PCGSelectorExByFiltersPrivate::FExFilterPointSelectorOperation>(this);
}

#if WITH_EDITOR
FText UPCGSelectorExByFiltersSettings::GetDefaultNodeTitle() const
{
	return PCGSelectorExByFiltersPrivate::SelectorExByFiltersTitle();
}

FText UPCGSelectorExByFiltersSettings::GetNodeTooltipText() const
{
	return LOCTEXT("Tooltip",
		"Selects what passes the connected PCGEx point, data or group filters (ANDed, as in Uber Filter). Domain says "
		"what is selected and what comes out: voxel cells (a Voxel Selector), DynMesh vertices, edges or triangles (a "
		"DynMesh Selector) or GC pieces (a GC Selection). Each element is filtered as the points its domain's "
		"Conversion makes: $Position in world space, the point's bounds and a $Seed from the position; there are no "
		"attributes and rotation is identity. Cluster filters are not supported. Invert selects everything else.");
}
#endif

UPCGUtilsPointSelectorData* UPCGSelectorExByFiltersSettings::CreatePointSelector(FPCGContext* InContext) const
{
	check(InContext);
	TArray<TObjectPtr<const UPCGExPointFilterFactoryData>> Filters;
	if (!PCGUtilsExFilterRunner::GatherPointFilters(InContext, PCGSelectorExByFiltersPins::FiltersLabel,
		PCGSelectorExByFiltersPrivate::SelectorExByFiltersTitle(), Filters))
	{
		return nullptr;
	}

	UPCGUtilsExFilterPointSelectorData* Selector = FPCGContext::NewObject_AnyThread<UPCGUtilsExFilterPointSelectorData>(InContext);
	for (const UPCGExPointFilterFactoryData* Filter : Filters)
	{
		// Keeps the filter alive with the selector, and folds it into the selector's Crc.
		Selector->AddDataDependency(Filter);
	}
	Selector->Filters = MoveTemp(Filters);
	return Selector;
}

TArray<FPCGPinProperties> UPCGSelectorExByFiltersSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	// The PCGEx base filter type: point, data and group filters all derive from it. Cluster filters fit the pin too
	// (they derive from the point filter type) and are refused with an error naming the input.
	FPCGPinProperties& FiltersPin = Pins.Emplace_GetRef(PCGSelectorExByFiltersPins::FiltersLabel, FPCGExDataTypeInfoFilter::AsId(), true, true);
	FiltersPin.SetRequiredPin();
#if WITH_EDITOR
	FiltersPin.Tooltip = LOCTEXT("FiltersTooltip",
		"PCGEx point, data or group filters (the output of Filter : nodes). Every one must pass for an element to be selected.");
#endif
	return Pins;
}

TOptional<EPCGUtilsSelectorDomain> PCGSelectorExByFilters::DomainOfSelectorType(const FPCGDataTypeBaseId& SelectorType)
{
	if (SelectorType == FPCGVoxelSelectorDataTypeInfo::AsId())
	{
		return EPCGUtilsSelectorDomain::Voxel;
	}
	if (SelectorType == FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId())
	{
		return EPCGUtilsSelectorDomain::DynMesh;
	}
	if (SelectorType == FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId())
	{
		return EPCGUtilsSelectorDomain::GC;
	}
	return {};
}

void PCGSelectorExByFilters::RegisterConversions()
{
	using namespace PCGSelectorExByFiltersPrivate;
	TArray<FPCGUtilsConversionHandle>& Handles = SelectorExConversionHandles();
	if (!Handles.IsEmpty())
	{
		return;
	}

	const FPCGDataTypeBaseId SelectorTypes[] = {
		FPCGVoxelSelectorDataTypeInfo::AsId(),
		FPCGUtilsDynMeshSelectionFactoryDataTypeInfo::AsId(),
		FPCGUtilsGeometryCollectionSelectionFactoryDataTypeInfo::AsId(),
	};
	for (const FPCGDataTypeBaseId& SelectorType : SelectorTypes)
	{
		// Exact types, as PCGEx's own set is flat: the cluster filter types derive from the point filter type and
		// must not be offered a conversion they would only fail at.
		for (const FPCGDataTypeBaseId& FilterType : PCGUtilsExFilterRunner::PointFilterTypes())
		{
			FPCGUtilsConversion Conversion;
			Conversion.FromType = FilterType;
			Conversion.bExactFromType = true;
			Conversion.ToType = SelectorType;
			Conversion.SettingsClass = UPCGSelectorExByFiltersSettings::StaticClass();
			Conversion.Message = LOCTEXT("ConversionMessage", "Insert SelectorEx | By Filters to use the filters as this selector");
			Conversion.ConfigureNode = [](UPCGSettings* Settings, const FPCGDataTypeBaseId& ToType)
			{
				UPCGSelectorExByFiltersSettings* Node = Cast<UPCGSelectorExByFiltersSettings>(Settings);
				const TOptional<EPCGUtilsSelectorDomain> Domain = DomainOfSelectorType(ToType);
				if (!Node || !Domain.IsSet())
				{
					return false;
				}
				Node->Domain = *Domain;
				return true;
			};
			const FPCGUtilsConversionHandle Handle = PCGUtilsConversions::Register(MoveTemp(Conversion));
			if (Handle != 0)
			{
				Handles.Add(Handle);
			}
		}
	}
}

void PCGSelectorExByFilters::UnregisterConversions()
{
	TArray<FPCGUtilsConversionHandle>& Handles = PCGSelectorExByFiltersPrivate::SelectorExConversionHandles();
	for (const FPCGUtilsConversionHandle Handle : Handles)
	{
		PCGUtilsConversions::Unregister(Handle);
	}
	Handles.Reset();
}

#undef LOCTEXT_NAMESPACE
