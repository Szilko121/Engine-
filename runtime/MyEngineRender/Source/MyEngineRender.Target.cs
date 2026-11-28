using UnrealBuildTool;

public class MyEngineRenderTarget : TargetRules
{
    public MyEngineRenderTarget(TargetInfo target) : base(target)
    {
        Type = TargetType.Game;
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        LinkType = TargetLinkType.Monolithic;
        BuildEnvironment = TargetBuildEnvironment.Unique;
        bShouldCompileAsDLL = true;
        GlobalDefinitions.Add("UE_LIBRARY_ENABLED=1");
        ExtraModuleNames.AddRange(new[] { "MyEngineRender", "UELibrary", "TP_ThirdPerson" });
    }
}
