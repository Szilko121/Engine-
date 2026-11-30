/**
 * @file main.cpp
 * @brief Entry point of MyEngine
 *
 * Initializes the application, its window, and the DirectX 12 renderer.
 */

#include "Core/Application.hpp"
#include "Renderer/DX12/LumenClearProbe.hpp"

#include <iostream>
#include <stdexcept>
#include <string_view>

int wmain(int argc, wchar_t** argv)
{
    try
    {
        if (argc > 1 && std::wstring_view(argv[1]) == L"--lumen-clear-test")
        {
            if (argc > 3)
                throw std::runtime_error("Usage: SzEngine Next.exe --lumen-clear-test [Unreal source root]");
            MyEngine::RunLumenClearProbe(argc == 3 ? argv[2] : MYENGINE_UNREAL_SHADER_ROOT);
            return EXIT_SUCCESS;
        }
        const std::wstring_view mode = argc > 1 ? argv[1] : L"";
        if (mode == L"--unreal-runtime" || mode == L"--unreal-demo")
            throw std::runtime_error("SzEngine Next opens scenes natively. Use --native-time-of-day or --play.");
        const bool benchmark = mode == L"--bmw-sunset" && argc >= 3 && std::wstring_view(argv[2]) == L"--benchmark";
        MyEngine::Application app(benchmark);
        if (benchmark && argc == 4) {
            const std::wstring_view profile = argv[3];
            if (profile == L"performance") app.SetGraphicsProfile(0);
            else if (profile == L"high") app.SetGraphicsProfile(1);
            else if (profile == L"ultra") app.SetGraphicsProfile(2);
            else throw std::runtime_error("Benchmark profile must be performance, high or ultra");
        }
        if (mode == L"--native-time-of-day" && argc == 5 &&
            std::wstring_view(argv[2]) == L"--reference-lighting" && std::wstring_view(argv[3]) == L"--capture") {
            app.OpenNativeTimeOfDay();
            app.ApplyReferenceLighting();
            app.Run(argv[4]);
            return EXIT_SUCCESS;
        }
        if (mode == L"--native-time-of-day")
            app.OpenNativeTimeOfDay();
        if (mode == L"--bmw-sunset") app.OpenBMWSunset();
        if (mode == L"--bmw-daylight") app.OpenBMWDaylight();
        if (mode == L"--bmw-saved") app.OpenSavedBMWScene();
        if (mode == L"--bmw-daylight-saved" && argc==5 && std::wstring_view(argv[3])==L"--capture") {
            app.OpenSavedBMWScene(true,argv[2]);
            app.Run(argv[4]);
            return EXIT_SUCCESS;
        }
        if (mode == L"--bmw-daylight-saved") app.OpenSavedBMWScene(true);
        if ((mode == L"--bmw-sunset" || mode == L"--bmw-daylight") && argc == 6 && std::wstring_view(argv[2]) == L"--time" &&
            std::wstring_view(argv[4]) == L"--capture") {
            const std::wstring_view name = argv[3];
            int preset = name == L"morning" ? 0 : name == L"noon" ? 1 : name == L"afternoon" ? 2 :
                name == L"sunset" ? 3 : name == L"night" ? 4 : -1;
            if (preset < 0) throw std::runtime_error("Time must be morning, noon, afternoon, sunset or night.");
            app.ApplyTimePreset(preset);
            app.Run(argv[5]);
            return EXIT_SUCCESS;
        }
        if ((mode == L"--bmw-sunset" || mode == L"--bmw-daylight") && argc == 3 &&
            std::wstring_view(argv[2]) == L"--save-scene") {
            app.SaveBMWScene();
            return EXIT_SUCCESS;
        }
        if (mode == L"--play" || ((mode == L"--native-time-of-day" || mode == L"--bmw-sunset" || mode == L"--bmw-daylight") &&
                argc == 3 && std::wstring_view(argv[2]) == L"--play"))
            app.StartPlay();
        if (argc == 3 && std::wstring_view(argv[1]) == L"--lumen-preview")
            MyEngine::RunLumenClearProbe(argv[2]);
        if ((mode == L"--bmw-sunset" || mode == L"--bmw-daylight" || mode == L"--bmw-saved" ||
             mode == L"--bmw-daylight-saved" || mode == L"--native-time-of-day") &&
            argc == 6 && std::wstring_view(argv[2]) == L"--capture" &&
            std::wstring_view(argv[4]) == L"--frames") {
            app.SetCaptureFrame(static_cast<UINT>(std::stoul(argv[5])));
            app.Run(argv[3]);
            return EXIT_SUCCESS;
        }
        if ((mode == L"--bmw-sunset" || mode == L"--bmw-daylight" || mode == L"--bmw-saved" ||
             mode == L"--bmw-daylight-saved" || mode == L"--native-time-of-day") &&
            argc == 4 && std::wstring_view(argv[2]) == L"--capture")
            app.Run(argv[3]);
        else
            app.Run();
    }
    catch (const std::exception& e)
    {
        std::cerr << "[FATAL] Unhandled exception: " << e.what() << std::endl;
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
