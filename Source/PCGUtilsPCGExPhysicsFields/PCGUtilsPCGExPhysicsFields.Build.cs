// Copyright Max Harris

using UnrealBuildTool;

// Experimental: samples Chaos physics fields (Field System components) as a PCGEx tensor.
// Kept in its own module so the rest of the interop plugin does not take Chaos / FieldSystemEngine dependencies.
public class PCGUtilsPCGExPhysicsFields : ModuleRules
{
    public PCGUtilsPCGExPhysicsFields(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

        PublicDependencyModuleNames.AddRange(
            new string[]
            {
                "Core",
                "CoreUObject",
                "Engine",
                "PCG",
                "PCGExCore",
                "PCGExElementsTensors",
                "Chaos",
                "FieldSystemEngine"
            }
        );
    }
}
