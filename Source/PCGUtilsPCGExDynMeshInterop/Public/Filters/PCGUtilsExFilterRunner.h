// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Data/Registry/PCGDataType.h"
#include "UObject/ObjectPtr.h"

class UPCGBasePointData;
class UPCGExPointFilterFactoryData;
struct FPCGContext;

/**
 * Runs PCGEx point and data filters outside a PCGEx node: the shared core of SelectEx | By Filters (DynMesh
 * vertices) and SelectorEx | By Filters (any domain's elements as points).
 *
 * PCGEx filters initialize against a PCGEx context, while a selector is evaluated inside whichever node consumes it,
 * whose context is a plain FPCGContext (or none, in tests). Each run therefore makes a short-lived PCGEx context that
 * borrows the consumer's execution source and node, so target-actor lookups resolve and filter errors land on the
 * node that evaluated the selector. Filters are ANDed in PCGEx order (stable by Priority), as Uber Filter runs them.
 */
namespace PCGUtilsExFilterRunner
{
	/**
	 * The filter kinds that can run on plain points: point, data (collection) and filter groups, exactly PCGEx's own
	 * PCGExFactories::PointFilters() set. Cluster (vtx/edge) filters are not in it: they need a cluster.
	 */
	PCGUTILSPCGEXDYNMESHINTEROP_API const TSet<FPCGDataTypeBaseId>& PointFilterTypes();

	/**
	 * Collects the filters on PinLabel of InContext. Logs, on the graph and naming the input index, each input that is
	 * not a PCGEx filter, and each that is a cluster filter; logs when the pin has no filter at all. False on any of
	 * those (nothing usable is returned then, so a partly wrong stack never silently selects something else).
	 */
	PCGUTILSPCGEXDYNMESHINTEROP_API bool GatherPointFilters(FPCGContext* InContext, FName PinLabel, const FText& NodeTitle,
		TArray<TObjectPtr<const UPCGExPointFilterFactoryData>>& OutFilters);

	/**
	 * Runs Filters over every point of Points. OutResults gets one entry per point, 1 where the point passed every
	 * filter. Consumer may be null (tests). False (already logged on the graph, naming NodeTitle) when no filter
	 * could initialize against the points. Points must stay alive for the call; an empty set passes trivially.
	 */
	PCGUTILSPCGEXDYNMESHINTEROP_API bool TestPoints(FPCGContext* Consumer, const TArray<TObjectPtr<const UPCGExPointFilterFactoryData>>& Filters,
		const UPCGBasePointData* Points, const FText& NodeTitle, TArray<int8>& OutResults);
}
