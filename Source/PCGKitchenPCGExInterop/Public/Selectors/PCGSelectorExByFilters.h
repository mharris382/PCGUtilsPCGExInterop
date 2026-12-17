// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Elements/PCGUtilsPointSelectorProvider.h"
#include "Selectors/PCGUtilsPointSelector.h"

#include "PCGSelectorExByFilters.generated.h"

class UPCGExPointFilterFactoryData;

/**
 * A point selector that selects the points passing a stack of PCGEx point, data or group filters (ANDed in PCGEx
 * order, as Uber Filter runs them). Works in every domain: the domain's wrapper shows its elements as points (see
 * Docs/PCGUtilsSelectors.md in PCGUtils) and this runs the filters on those points.
 */
UCLASS(ClassGroup=(Procedural))
class PCGKITCHENPCGEXINTEROP_API UPCGUtilsExFilterPointSelectorData : public UPCGUtilsPointSelectorData
{
	GENERATED_BODY()

public:
	/** The filter stack. Its node records each filter as a data dependency, which is what folds them into the Crc. */
	UPROPERTY()
	TArray<TObjectPtr<const UPCGExPointFilterFactoryData>> Filters;

	virtual TSharedPtr<const FPCGUtilsPointSelectorOperation> CreateOperation(FPCGContext* Context) const override;
};

namespace PCGSelectorExByFiltersPins
{
	/** The PCGEx filters input; the same label PCGEx gives its own filter inputs. */
	inline const FName FiltersLabel = TEXT("Filters");
}

/**
 * SelectorEx | By Filters: PCGEx filters as a Selector, which belongs to no one domain. In the palette once, drawn
 * compact. Wired
 * onto a Voxel Selector, DynMesh Selector or GC Selection pin, the matching Selector | To node is inserted, and that
 * node's Conversion says how the domain's elements are shown to the filters as points.
 *
 * Dropping a wire from a PCGEx point, data or group filter onto a Selector pin inserts this node; onto a Voxel,
 * DynMesh or GC selector pin, this node and the Selector | To node (the module registers the conversion at startup).
 *
 * Each element is filtered as the point(s) the Selector | To node's Conversion makes: $Position (world space), the point's
 * bounds, and $Seed from the position. Rotation is identity and there are no attributes, so filters that read
 * attributes or $Rotation find nothing.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Selectors",
	meta=(Keywords="Selector SelectorEx PCGEx Filter Filters Uber Point Points Predicate"))
class PCGKITCHENPCGEXINTEROP_API UPCGSelectorExByFiltersSettings : public UPCGUtilsPointSelectorProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("SelectorExByFilters"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;

	/** Drawn compact with the conversion arrow, like Selector | To: it is the filter-to-selector conversion the editor inserts. */
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool GetCompactNodeIcon(FName& OutCompactNodeIcon) const override;
#endif

protected:
	virtual UPCGUtilsPointSelectorData* CreatePointSelector(FPCGContext* InContext) const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
};

namespace PCGSelectorExByFilters
{
	/**
	 * Registers "PCGEx point, data or group filter -> SelectorEx | By Filters" for the Selector pin type, so the PCG
	 * editor inserts the node when such a filter is wired onto a Selector pin, and this node plus the Selector | To
	 * node when it is wired onto a Voxel Selector, DynMesh Selector or GC Selection pin. Called by the module at
	 * startup; idempotent.
	 */
	PCGKITCHENPCGEXINTEROP_API void RegisterConversions();

	/** Removes what RegisterConversions added. Called by the module at shutdown. */
	PCGKITCHENPCGEXINTEROP_API void UnregisterConversions();
}
