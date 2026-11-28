using UnrealBuildTool;
public class TP_ThirdPerson : ModuleRules
{
    public TP_ThirdPerson(ReadOnlyTargetRules target) : base(target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput", "UMG", "Slate" });
    }
}
