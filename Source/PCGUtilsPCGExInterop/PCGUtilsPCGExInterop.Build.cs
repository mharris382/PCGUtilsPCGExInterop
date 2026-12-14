// Copyright Max Harris

using UnrealBuildTool;

/**
 * The bridge between PCGUtils and PCGExtendedToolkit. Everything in it needs both: a conversion that lets one
 * plugin's data plug into the other's pins, or a feature built from both libraries (Tensor : Voxel Air Flow).
 * A node that only needs one of the two belongs in that plugin, or in the project that uses it.
 */
public class PCGUtilsPCGExInterop : ModuleRules
{
    public PCGUtilsPCGExInterop(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
                "CoreUObject",
                "Engine",
                "PCG",
                "PCGUtilsCore",
                "PCGExCore",
                // SelectorEx | By Filters: PCGEx filters as a PCGUtils Selector.
                "PCGExFilters",
                "PCGUtilsSelectors",
                // PainterEx | Noise: PCGEx Noise3D definitions as a PCGUtils Painter.
                "PCGExNoise3D",
                "PCGUtilsDynMeshCore",
                "PCGUtilsDynMesh",
                "PCGUtilsPainter",
                "GeometryScriptingCore",
                // Tensor : Voxel Air Flow: a PCGEx tensor solved from PCGUtils voxel sets.
                "PCGExElementsTensors",
                "PCGUtilsVoxel"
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
                "PCGUtilsGeometryCollection",
                "PCGUtilsFracture",
                "DataflowCore"
            }
        );

        // The GC selector headers reached through PCGUtilsSelectors name FGeometryCollection, which lives in Chaos.
        SetupModulePhysicsSupport(Target);
    }
}
