// Copyright Max Harris

using UnrealBuildTool;

public class PCGUtilsPCGExDynMeshInterop : ModuleRules
{
    public PCGUtilsPCGExDynMeshInterop(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        // The elements here derive from PCGUtilsDynMesh settings classes and declare pins carrying PCGEx
        // match rule data, so both libraries are part of this module's public surface.
        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
                "CoreUObject",
                "Engine",
                "PCG",
                "PCGUtilsCore",
                "PCGUtilsDynMesh",
                "PCGExCore",
                "PCGExMatching",
                // DynMeshEx | Merge appends meshes itself.
                "DynamicMesh",
                "GeometryCore",
                "GeometryFramework",
                "PCGGeometryScriptInterop",
                // PainterEx | Noise is a PCGUtils Painter fed by PCGEx Noise3D definitions.
                "PCGUtilsPainter",
                "PCGExNoise3D",
                "GeometryScriptingCore",
                // SelectEx | By Filters runs PCGEx point and data filters over a mesh's vertices.
                "PCGExFilters",
                // Vertex color helpers (PCGUtilsDynMeshAttributeHelpers).
                "PCGUtils",
                // SelectorEx | By Filters is a point selector node, wrapped per domain (Voxel, DynMesh, GC).
                "PCGUtilsSelectors",
                // It registers conversions against the Voxel and GC selector pin types, and its tests build both.
                "PCGUtilsVoxel",
                "PCGUtilsFracture",
                // Tensor : Voxel Air Flow is a PCGEx tensor solved from voxel sets.
                "PCGExElementsTensors"
            }
        );

        PrivateDependencyModuleNames.AddRange(
            new string[]
            {
            }
        );

        // The GC selector headers reached through PCGUtilsSelectors name FGeometryCollection, which lives in Chaos.
        SetupModulePhysicsSupport(Target);
    }
}
