#include "SzEditor/EditorApp.h"
#include <objbase.h>

int main(int argc, char** argv) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    sz::editor::EditorOptions o;
#ifndef NDEBUG
    o.debugLayer = true;
#endif
    wchar_t taaEnv[8]{};
    if(GetEnvironmentVariableW(L"SZENGINE_TAA",taaEnv,8)&&taaEnv[0]==L'0')o.taaEnabled=false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--project" && i + 1 < argc) o.projectPath = sz::PathFromUtf8(argv[++i]);
        else if (a == "--render-size" && i+2<argc) { o.renderWidth=std::clamp(std::atoi(argv[++i]),16,8192); o.renderHeight=std::clamp(std::atoi(argv[++i]),16,8192); }
        else if (a == "--preview-material" && i+1<argc) o.previewMaterial=argv[++i];
        else if (a == "--scene" && i + 1 < argc) o.startupScene = sz::PathFromUtf8(argv[++i]);
        else if (a == "--export-windows" && i + 1 < argc) o.exportWindowsDirectory = sz::PathFromUtf8(argv[++i]);
        else if (a == "--debug-layer") o.debugLayer = true;
        else if (a == "--no-debug-layer") o.debugLayer = false;
        else if (a == "--gpu-validation") { o.debugLayer = true; o.gpuValidation = true; }
        else if (a == "--capture" && i + 1 < argc) o.capturePath = sz::PathFromUtf8(argv[++i]);
        else if (a == "--play") o.startPlaying = true;
        else if (a == "--bmw-daylight") o.openBMW = true;
        else if (a == "--bmw-palm-showcase") o.openPalmShowcase = true;
        else if (a == "--gta-demo") o.openGTADemo = true;
        else if (a == "--no-vsync") { o.vsync = false; o.vsyncExplicit = true; }
        else if (a == "--vsync") { o.vsync = true; o.vsyncExplicit = true; }
        else if (a == "--frame-stats") o.frameStats = true;
        else if (a == "--warmup-frames" && i+1<argc) o.warmupFrames=std::clamp(std::atoi(argv[++i]),0,100000);
        else if (a == "--frame-stats-file" && i+1<argc) {o.frameStats=true;o.frameStatsFile=sz::PathFromUtf8(argv[++i]);}
        else if (a == "--stress-objects" && i+1<argc) o.stressObjects=std::clamp(std::atoi(argv[++i]),0,250000);
        else if (a == "--stress-lights" && i+1<argc) o.stressLights=std::clamp(std::atoi(argv[++i]),0,10000);
        else if (a == "--atmosphere" && i+1<argc) {
            const std::string mode=argv[++i];
            if(mode=="physical") o.atmosphereMode=1;
            else if(mode=="legacy") o.atmosphereMode=0;
            else { CoUninitialize(); return 2; }
        }
        else if (a == "--paint-closeup") o.paintCloseup=true;
        else if (a == "--red-sun-test") o.redSunTest=true;
        else if (a == "--animate-sun") o.animateSun=true;
        else if (a == "--sun-cycle-minutes" && i+1<argc) o.sunCycleMinutes=std::clamp(float(std::atof(argv[++i])),2.0f,60.0f);
        else if (a == "--render-time-offset" && i+1<argc) o.renderTimeOffset=std::clamp(float(std::atof(argv[++i])),0.0f,86400.0f);
        else if (a == "--sun-elevation" && i+1<argc) o.sunElevationOverride=std::clamp(float(std::atof(argv[++i])),-90.0f,90.0f);
        else if (a == "--sun-sweep" && i+2<argc) {
            o.sunSweepStart=std::clamp(float(std::atof(argv[++i])),-90.0f,90.0f);
            o.sunSweepEnd=std::clamp(float(std::atof(argv[++i])),-90.0f,90.0f);
        }
        else if (a == "--sun-transform-sweep" && i+2<argc) {
            o.sunSweepStart=std::clamp(float(std::atof(argv[++i])),-90.0f,90.0f);
            o.sunSweepEnd=std::clamp(float(std::atof(argv[++i])),-90.0f,90.0f);
            o.sunTransformSweep=true;
        }
        else if (a == "--tonemap" && i + 1 < argc) {
            const std::string mode=argv[++i];
            if(mode=="legacy") o.toneMapping=0;
            else if(mode=="agx") o.toneMapping=1;
            else if(mode=="punchy") o.toneMapping=2;
            else if(mode=="golden") o.toneMapping=3;
            else { CoUninitialize(); return 2; }
        }
        else if (a == "--msaa" && i + 1 < argc) { o.msaa = std::atoi(argv[++i]); o.msaaExplicit = true; }
        else if (a == "--legacy-sun-projection") { o.legacySunProjection=true; }
        else if (a == "--freeze-render-time") { o.comparisonFreeze=true; }
        else if (a == "--capture-viewport") { o.captureViewport=true; }
        else if (a == "--async-capture") { o.asyncCapture=true; }
        else if (a == "--capture-sequence" && i+1<argc) { o.captureSequence=std::clamp(std::atoi(argv[++i]),1,120); }
        else if (a == "--no-taa") { o.taaEnabled=false; }
        else if (a == "--taa") { o.taaEnabled=true; }
        else if (a == "--sun-contact-shadows") { o.sunContactShadows=true; }
        else if (a == "--no-shadows") { o.shadows = false; o.shadowsExplicit = true; }
        else if (a == "--no-instancing") o.instancing=false;
        else if (a == "--motion-debug") o.motionDebug=true;
        else if (a == "--gi-off"){o.ddgi.overrideCamera=true;o.ddgi.enabled=false;}
        else if (a == "--gi-on"){o.ddgi.overrideCamera=true;o.ddgi.enabled=true;}
        else if (a == "--gi-rays" && i+1<argc){
            const int rays=std::atoi(argv[++i]);
            if(rays!=64&&rays!=128&&rays!=256&&rays!=512){CoUninitialize();return 2;}
            o.ddgi.overrideCamera=true;o.ddgi.rays=rays;
        }
        else if (a == "--gi-debug" && i+1<argc){
            o.ddgi.debug=std::atoi(argv[++i]);if(o.ddgi.debug<0||o.ddgi.debug>4){CoUninitialize();return 2;}
        }
        else if (a == "--gbuffer-debug" && i+1<argc){o.gBufferDebug=std::atoi(argv[++i]);if(o.gBufferDebug<2||o.gBufferDebug>8){CoUninitialize();return 2;}}
        else if (a == "--frames" && i + 1 < argc) o.maxFrames = std::atoi(argv[++i]);
        else if (a == "--sm" && i + 1 < argc) o.shaderModel = argv[++i];
    }
    if (!o.capturePath.empty() && o.maxFrames < 1) o.maxFrames = 3;
    if ((o.legacySunProjection||o.comparisonFreeze||o.captureViewport||o.captureSequence>0||o.redSunTest||o.asyncCapture||o.paintCloseup) && o.capturePath.empty()) { CoUninitialize(); return 2; }
    sz::editor::EditorApp app;
    int rc = app.Run(o);
    CoUninitialize();
    return rc;
}
