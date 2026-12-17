// Copyright Max Harris

#pragma once

#include "CoreMinimal.h"
#include "Factories/PCGUtilsDynMeshFactoryProvider.h"
#include "Factories/PCGUtilsDynMeshPainterFactory.h"
#include "GeometryScript/GeometryScriptTypes.h"
#include "Types/PCGUtilsDynMeshSpace.h"

#include "PCGPainterExNoise.generated.h"

class UPCGExNoise3DFactoryData;

/** Immutable configuration for a Painter sampling a stack of PCGEx Noise3D definitions at every vertex. */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Painters")
class PCGKITCHENPCGEXINTEROP_API UPCGPainterExNoiseFactoryData : public UPCGUtilsDynMeshPainterFactoryData
{
	GENERATED_BODY()

public:
	/** The noise stack, in PCGEx order (stable by Priority), exactly as Uber Noise combines it. */
	UPROPERTY()
	TArray<TObjectPtr<const UPCGExNoise3DFactoryData>> Noises;

	UPROPERTY()
	EPCGUtilsDynMeshPainterValueType ValueType = EPCGUtilsDynMeshPainterValueType::Scalar;

	UPROPERTY()
	FGeometryScriptColorFlags ColorChannels;

	UPROPERTY()
	EPCGUtilsDynMeshSpace Space = EPCGUtilsDynMeshSpace::World;

protected:
	virtual TSharedPtr<FPCGUtilsDynMeshPainterOperation> CreateOperationInternal() const override;
	virtual void AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const override;
};

namespace PCGPainterExNoisePins
{
	/** The Noise3D input; the label PCGEx gives its own noise inputs (Uber Noise's Noises pin). */
	inline const FName NoisesLabel = TEXT("Noises");
}

/**
 * PainterEx | Noise: PCGEx noise as a Painter. Uber Noise, sampled per DynMesh vertex instead of per point.
 *
 * Connect any number of PCGEx Noise3D definitions (Perlin, Simplex, Worley, FBM, ...) to the Noises pin. They are
 * stacked with their own weights and blend modes exactly as Uber Noise stacks them, and sampled at each vertex's
 * position. Scalar paints the noise's double value; Color paints its Vector4 value as RGBA on the chosen channels.
 *
 * Drawn compact, as a conversion: wiring a Noise3D output onto any Painter pin inserts this node (the module
 * registers the conversion at startup), so a noise plugs straight into a Painter pin.
 */
UCLASS(BlueprintType, ClassGroup=(Procedural), Category="PCGUtils|DynMesh|Painters",
	meta=(Keywords="DynMesh DynMeshEx PCGEx Painter noise uber perlin simplex worley fbm voronoi procedural texture convert"))
class PCGKITCHENPCGEXINTEROP_API UPCGPainterExNoiseProviderSettings : public UPCGUtilsDynMeshFactoryProviderSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("PainterExNoise"); }
	virtual FText GetUndecoratedNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;

	/** Drawn compact with the conversion arrow: it is the noise-to-Painter conversion the editor inserts. */
	virtual bool ShouldDrawNodeCompact() const override { return true; }
	virtual bool GetCompactNodeIcon(FName& OutCompactNodeIcon) const override;
#endif

	/** Scalar paints the noise value, which the consumer broadcasts to its Write Channels. Color paints the noise's RGBA. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshPainterValueType ValueType = EPCGUtilsDynMeshPainterValueType::Scalar;

	/** The channels the color defines; the consumer leaves every other channel as it was. Color only. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings",
		meta=(PCG_Overridable, EditCondition="ValueType == EPCGUtilsDynMeshPainterValueType::Color", EditConditionHides))
	FGeometryScriptColorFlags ColorChannels;

	/**
	 * Where the noise is sampled. World matches Uber Noise on points from DynMesh To Points, so moving a target
	 * moves it through the noise; DynMesh Local keeps the pattern stuck to the mesh.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", meta=(PCG_Overridable))
	EPCGUtilsDynMeshSpace Space = EPCGUtilsDynMeshSpace::World;

	/** Where several Painters share a pin, the one with the higher Priority is evaluated first. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Settings", AdvancedDisplay, meta=(PCG_Overridable))
	int32 Priority = 0;

	virtual FName GetMainOutputPin() const override;
	virtual UPCGUtilsDynMeshFactoryData* CreateFactory(
		FPCGContext* InContext, UPCGUtilsDynMeshFactoryData* InFactory = nullptr) const override;

protected:
	virtual const FPCGDataTypeBaseId& GetFactoryTypeId() const override;
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
};

namespace PCGPainterExNoise
{
	/**
	 * Registers "PCGEx Noise3D -> PainterEx | Noise" for the DynMesh Painter and DynMesh Vertex Value pin types, so
	 * the PCG editor inserts the node when a noise is wired onto a Painter pin (Paint Vertex Color, Painter | Blend,
	 * ...) or a vertex value pin (Displace, ...). Called by the module at startup; idempotent.
	 */
	PCGKITCHENPCGEXINTEROP_API void RegisterConversions();

	/** Removes what RegisterConversions added. Called by the module at shutdown. */
	PCGKITCHENPCGEXINTEROP_API void UnregisterConversions();
}
