using UnrealBuildTool;

public class MyEngineRenderEditorTarget : TargetRules
{
    public MyEngineRenderEditorTarget(TargetInfo target) : base(target)
    {
        Type = TargetType.Editor;
        DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.Add("MyEngineRender");
    }
}
