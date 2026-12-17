// Copyright Max Harris

using UnrealBuildTool;

/**
 * The bridge between PCGKitchen and PCGExtendedToolkit. Everything in it needs both: a conversion that lets one
 * plugin's data plug into the other's pins, or a feature built from both libraries (Tensor : Voxel Air Flow).
 * A node that only needs one of the two belongs in that plugin, or in the project that uses it.
 */
public class PCGKitchenPCGExInterop : ModuleRules
{
    public PCGKitchenPCGExInterop(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
                "CoreUObject",
                "Engine",
                "PCG",
                "PCGKitchenCore",
                "PCGExCore",
                // SelectorEx | By Filters: PCGEx filters as a PCGKitchen Selector.
                "PCGExFilters",
                "PCGKitchenSelectors",
                // PainterEx | Noise: PCGEx Noise3D definitions as a PCGKitchen Painter.
                "PCGExNoise3D",
                "PCGKitchenDynMeshCore",
                "PCGKitchenDynMesh",
                "PCGKitchenPainter",
                "GeometryScriptingCore",
                // Tensor : Voxel Air Flow: a PCGEx tensor solved from PCGKitchen voxel sets.
                "PCGExElementsTensors",
                "PCGKitchenVoxel"
            }
        );

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
                "DynamicMesh",
                "GeometryCore",
                "GeometryFramework",
                "PCGGeometryScriptInterop",
                // The SelectorEx tests build GC selections and resolve them.
                "PCGKitchenGeometryCollection",
                "PCGKitchenFracture",
                "DataflowCore"
            }
        );

        // The GC selector headers reached through PCGKitchenSelectors name FGeometryCollection, which lives in Chaos.
        SetupModulePhysicsSupport(Target);
    }
}
