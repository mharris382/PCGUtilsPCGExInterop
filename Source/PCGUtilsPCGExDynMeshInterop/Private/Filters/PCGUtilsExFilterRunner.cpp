// Copyright Max Harris

#include "Filters/PCGUtilsExFilterRunner.h"

#include "Containers/PCGExManagedObjects.h"
#include "Core/PCGExContext.h"
#include "Core/PCGExFilterTypeSets.h"
#include "Core/PCGExMTCommon.h"
#include "Core/PCGExPointFilter.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGExData.h"
#include "Data/PCGExPointIO.h"
#include "PCGContext.h"
#include "PCGExFilterCommon.h"
#include "Utils/PCGLogErrors.h"

#define LOCTEXT_NAMESPACE "PCGUtilsExFilterRunner"

namespace PCGUtilsExFilterRunnerPrivate
{
	/** Releases a context the way PCG does, whether or not something still holds its handle. */
	struct FReleaseExFilterContext
	{
		void operator()(FPCGContext* InContext) const { FPCGContext::Release(InContext); }
	};

	TUniquePtr<FPCGExContext, FReleaseExFilterContext> MakeExFilterContext(const FPCGContext* Consumer)
	{
		TUniquePtr<FPCGExContext, FReleaseExFilterContext> FilterContext(new FPCGExContext());
		if (Consumer)
		{
			FilterContext->ExecutionSource = Consumer->ExecutionSource;
			FilterContext->Node = Consumer->Node;
		}
		return FilterContext;
	}
}

const TSet<FPCGDataTypeBaseId>& PCGUtilsExFilterRunner::PointFilterTypes()
{
	return PCGExFactories::PointFilters();
}

bool PCGUtilsExFilterRunner::GatherPointFilters(FPCGContext* InContext, FName PinLabel, const FText& NodeTitle,
	TArray<TObjectPtr<const UPCGExPointFilterFactoryData>>& OutFilters)
{
	check(InContext);
	OutFilters.Reset();

	bool bAllUsable = true;
	const TArray<FPCGTaggedData> Inputs = InContext->InputData.GetInputsByPin(PinLabel);
	for (int32 Index = 0; Index < Inputs.Num(); ++Index)
	{
		const UPCGData* Data = Inputs[Index].Data;
		if (!Data)
		{
			continue;
		}
		const UPCGExPointFilterFactoryData* Filter = Cast<const UPCGExPointFilterFactoryData>(Data);
		if (!Filter)
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NotAFilter",
				"{0}: {1} input {2} is {3}; expected a PCGEx filter (the output of a Filter : node)."),
				NodeTitle, FText::FromName(PinLabel), FText::AsNumber(Index), FText::FromString(Data->GetClass()->GetName())), InContext);
			bAllUsable = false;
			continue;
		}
		if (!PointFilterTypes().Contains(Filter->GetDataTypeId()))
		{
			PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("ClusterFilter",
				"{0}: {1} input {2} ({3}) is a filter of type {4}; only point, data and group filters can run here, because "
				"the elements are tested as plain points with no cluster. Cluster (vtx/edge) filters are not supported."),
				NodeTitle, FText::FromName(PinLabel), FText::AsNumber(Index), FText::FromString(Filter->GetClass()->GetName()),
				FText::FromString(Filter->GetDataTypeId().ToString())), InContext);
			bAllUsable = false;
			continue;
		}
		OutFilters.AddUnique(Filter);
	}

	if (!bAllUsable)
	{
		OutFilters.Reset();
		return false;
	}
	if (OutFilters.IsEmpty())
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoFilters",
			"{0} needs at least one PCGEx filter on its {1} pin; none is connected."), NodeTitle, FText::FromName(PinLabel)), InContext);
		return false;
	}
	return true;
}

bool PCGUtilsExFilterRunner::TestPoints(FPCGContext* Consumer, const TArray<TObjectPtr<const UPCGExPointFilterFactoryData>>& Filters,
	const UPCGBasePointData* Points, const FText& NodeTitle, TArray<int8>& OutResults)
{
	using namespace PCGUtilsExFilterRunnerPrivate;

	OutResults.Reset();
	if (!Points)
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoPoints", "{0}: there are no points to run the filters on."), NodeTitle), Consumer);
		return false;
	}
	const int32 NumPoints = Points->GetNumPoints();
	OutResults.Init(0, NumPoints);
	if (NumPoints == 0)
	{
		return true;
	}
	if (Filters.IsEmpty())
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("NoFiltersToRun", "{0} has no filters to run."), NodeTitle), Consumer);
		return false;
	}

	// Declared first so it is released last, after every PCGEx object that refers to it.
	const TUniquePtr<FPCGExContext, FReleaseExFilterContext> FilterContext = MakeExFilterContext(Consumer);

	const TSharedRef<PCGExData::FPointIO> Source = MakeShared<PCGExData::FPointIO>(FilterContext->GetWeakSelfHandle(), Points);
	const TSharedRef<PCGExData::FFacade> Facade = MakeShared<PCGExData::FFacade>(Source);
	// Readers load every value up front: nothing here fetches per scope the way a PCGEx processor does.
	Facade->bSupportsScopedGet = false;

	const TSharedRef<PCGExPointFilter::FManager> Manager = MakeShared<PCGExPointFilter::FManager>(Facade);
	if (!Manager->Init(FilterContext.Get(), Filters))
	{
		PCGLog::LogErrorOnGraph(FText::Format(LOCTEXT("FiltersFailed",
			"{0}: none of the {1} connected filters could initialize against the {2} points; each filter's own warning says why."),
			NodeTitle, FText::AsNumber(Filters.Num()), FText::AsNumber(NumPoints)), Consumer);
		OutResults.Reset();
		return false;
	}

	Manager->Test(PCGExMT::FScope(0, NumPoints), OutResults, /*bParallel=*/true);
	return true;
}

#undef LOCTEXT_NAMESPACE
