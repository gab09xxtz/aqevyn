using UnrealBuildTool;

public class AQEVYN : ModuleRules
{
    public AQEVYN(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new string[]
        {
            "Core", "CoreUObject", "Engine", "HTTP", "Json", "JsonUtilities"
        });
    }
}