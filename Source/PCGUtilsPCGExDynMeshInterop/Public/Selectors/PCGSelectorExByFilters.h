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
class PCGUTILSPCGEXDYNMESHINTEROP_API UPCGUtilsExFilterPointSelectorData : public UPCGUtilsPointSelectorData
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
 * SelectorEx | By Filters: PCGEx filters as a selector of any domain. In the palette once per domain, as
 * "SelectorEx | By Filters (Voxel)", "(DynMesh)" and "(GC)"; Domain on the node says which, and so what comes out
 * (a Voxel Selector, a DynMesh Selector or a GC Selection).
 *
 * Dropping a wire from a PCGEx point, data or group filter onto any of those selector pins inserts this node, set
 * to that pin's domain (the module registers the conversion at startup).
 *
 * Each element is filtered as the point(s) its domain's Conversion makes: $Position (world space), the point's
 * bounds, and $Seed from the position. Rotation is identity and there are no attributes, so filters that read
 * attributes or $Rotation find nothing. For DynMesh vertex colors, normals and the mesh's @Data use
 * SelectEx | By Filters.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|Selectors", PrioritizeCategories="Domain",
	meta=(Keywords="Selector SelectorEx PCGEx Filter Filters Uber Point Points Predicate"))
class PCGUTILSPCGEXDYNMESHINTEROP_API UPCGSelectorExByFiltersSettings : public UPCGUtilsPointSelectorProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("SelectorExByFilters"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

protected:
	virtual UPCGUtilsPointSelectorData* CreatePointSelector(FPCGContext* InContext) const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
};

namespace PCGSelectorExByFilters
{
	/** The domain whose selector pin type is SelectorType; unset when SelectorType is none of the three. */
	PCGUTILSPCGEXDYNMESHINTEROP_API TOptional<EPCGUtilsSelectorDomain> DomainOfSelectorType(const FPCGDataTypeBaseId& SelectorType);

	/**
	 * Registers "PCGEx point, data or group filter -> SelectorEx | By Filters" for the Voxel Selector, DynMesh Selector
	 * and GC Selection pin types, so the PCG editor inserts the node, set to the pin's domain, when such a filter is
	 * wired onto one of those pins. Called by the module at startup; idempotent.
	 */
	PCGUTILSPCGEXDYNMESHINTEROP_API void RegisterConversions();

	/** Removes what RegisterConversions added. Called by the module at shutdown. */
	PCGUTILSPCGEXDYNMESHINTEROP_API void UnregisterConversions();
}
