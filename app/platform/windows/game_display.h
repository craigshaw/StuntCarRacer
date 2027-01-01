#pragma once
#include <windows.h>
#include "launcher/native_display_settings.h"
#include <cstdint>
#include <vector>

namespace scr::runtime {
class WindowsBackBuffer {
public:
    WindowsBackBuffer()=default;
    ~WindowsBackBuffer();
    WindowsBackBuffer(const WindowsBackBuffer&)=delete;
    WindowsBackBuffer& operator=(const WindowsBackBuffer&)=delete;

    template<class Draw> void paint(HDC target,int width,int height,Draw draw){
        const auto dc=acquire(target,width,height);
        {
            const PaintState state(dc);
            draw(dc);
        }
        present(target);
    }
    void reset() noexcept;
private:
    class PaintState {
    public:
        explicit PaintState(HDC);
        ~PaintState();
        PaintState(const PaintState&)=delete;
        PaintState& operator=(const PaintState&)=delete;
    private:
        HDC dc_;
        int saved_;
    };
    HDC acquire(HDC target,int width,int height);
    void present(HDC target) const;
    HDC dc_{};
    HBITMAP bitmap_{};
    HGDIOBJ stockBitmap_{};
    int width_{},height_{};
};

class WindowsGameDisplay {
public:
    WindowsGameDisplay();
    ~WindowsGameDisplay();
    WindowsGameDisplay(const WindowsGameDisplay&)=delete;
    WindowsGameDisplay& operator=(const WindowsGameDisplay&)=delete;
    void fullscreen(HWND,bool);
    void apply(HWND,const NativeDisplayPreferences&,bool forceWindowScale=false);
    void beginSettings(HWND);
    void endSettings(HWND,bool applied);
    void monitorChanged(HWND);
    bool isFullscreen()const noexcept{return fullscreen_;}
    void paint(HDC,int width,int height,const std::vector<std::uint32_t>&,const NativeDisplayPreferences&);
    void paintSplit(HDC,int width,int height,const std::array<const std::vector<std::uint32_t>*,2>&,const NativeDisplayPreferences&);
    void overlay(HDC,int width,int height,const NativeDisplaySettings&,const std::wstring& error);
    static std::optional<unsigned> overlayHit(int width,int height,const NativeDisplaySettings&,POINT);
    void fpsOverlay(HDC,int width,int height,double framesPerSecond);
    void ghostFeedback(HDC,int width,int height,const std::wstring&,bool warning);
private:
    ULONG_PTR token_{};
    bool fullscreen_{};
    LONG_PTR windowStyle_{};
    WINDOWPLACEMENT placement_{sizeof(WINDOWPLACEMENT)};
    NativeDisplayPreferences windowedPreferences_{};
    bool windowedPreferencesApplied_{},settingsFullscreen_{};
    WINDOWPLACEMENT settingsPlacement_{sizeof(WINDOWPLACEMENT)},settingsWindowedPlacement_{sizeof(WINDOWPLACEMENT)};
    struct Sample {unsigned first,second,weight;};
    std::vector<Sample> columns_,rows_;
    std::vector<std::uint32_t> horizontal_,filtered_,filterSource_;
    unsigned filterWidth_{};
    void filter(const std::vector<std::uint32_t>&,int width,int height,unsigned sourceWidth);
};
} // namespace scr::runtime
