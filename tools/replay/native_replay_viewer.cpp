#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <xinput.h>
#include "race/race_scene.h"
#include "frame_timing.h"
#include "little_ramp_draft.h"
#include "little_ramp_controls.h"
#include "little_ramp_map_view.h"
#include "presentation/native_track_preview.h"
#include "state/replay_io.h"
#include "platform/windows/drive_input.h"
#include "platform/windows/audio_output.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Scene=scr::runtime::RaceScene;
using scr::replay::FrameTiming;
using scr::replay::LittleRampDraft;
using scr::replay::LittleRampLayout;
using scr::replay::Corner;
using scr::replay::RoadRun;
using scr::replay::GridCell;
using scr::replay::ElevationStretch;
using scr::replay::Gradient;
using scr::replay::takeoffSegment;
using scr::replay::landingSegment;
using scr::replay::editableSegment;
using scr::replay::elevationSegment;
struct Options {
    std::filesystem::path trackDraft;
    std::filesystem::path chip,payload,assetPack,inputs,reference,trace,report,framesDirectory,audioWav,recordingsDirectory=L"analysis/live-driving";
    std::vector<unsigned> snapshots;std::vector<double> smoothSnapshots;
    unsigned startTick{},track{},startupSteps=256;bool headless{},paused{},interpolate{true},live{};
};
struct ExportedFrame {unsigned tick{};std::filesystem::path path;scr::RenderStatistics statistics{};};
struct ExportedSmoothFrame {double position{};std::filesystem::path path;};
struct InterpolationCheck {unsigned samples{},changedSamples{},exactEndpoints{},seekSamples{};double milliseconds{};};
std::uint64_t pixelHash(const std::vector<std::uint32_t>& pixels){
    std::uint64_t hash=14695981039346656037ULL;
    for(auto pixel:pixels){hash^=pixel;hash*=1099511628211ULL;}return hash;
}
struct RenderCoverage {
    unsigned nearFrames{},highlightFrames{};
    std::uint64_t queueEntries{},fillCommands{},highlightCommands{},highlightPixels{};
    void add(const scr::RenderStatistics& stats){
        nearFrames+=stats.nearQueueEntries>0;highlightFrames+=stats.edgeHighlightPixels>0;
        queueEntries+=stats.nearQueueEntries;fillCommands+=stats.nearFillCommands;
        highlightCommands+=stats.edgeHighlightCommands;highlightPixels+=stats.edgeHighlightPixels;
    }
};
std::string utf8(const std::wstring& value){
    if(value.empty())return {};
    const int count=WideCharToMultiByte(CP_UTF8,0,value.data(),int(value.size()),nullptr,0,nullptr,nullptr);
    std::string result(std::size_t(count),'\0');WideCharToMultiByte(CP_UTF8,0,value.data(),int(value.size()),result.data(),count,nullptr,nullptr);return result;
}
std::string jsonString(const std::string& value){
    std::string out="\"";for(char c:value){if(c=='"'||c=='\\'){out+='\\';out+=c;}else if(c=='\n')out+="\\n";else if(c=='\r')out+="\\r";else if(static_cast<unsigned char>(c)>=32)out+=c;}return out+'"';
}
Options parse(){
    int count=0;auto args=CommandLineToArgvW(GetCommandLineW(),&count);if(!args)throw std::runtime_error("Cannot parse command line");
    Options o;
    try{for(int n=1;n<count;++n){
        const std::wstring key=args[n];
        if(key==L"--headless"){o.headless=true;continue;}if(key==L"--paused"){o.paused=true;continue;}
        if(key==L"--no-interpolation"){o.interpolate=false;continue;}
        if(key==L"--live"){o.live=true;o.paused=true;continue;}
        if(n+1==count)throw std::runtime_error("Missing command-line value");const std::wstring value=args[++n];
        if(key==L"--chip")o.chip=value;else if(key==L"--payload")o.payload=value;else if(key==L"--inputs")o.inputs=value;
        else if(key==L"--reference")o.reference=value;else if(key==L"--trace")o.trace=value;else if(key==L"--report")o.report=value;
        else if(key==L"--frames-dir")o.framesDirectory=value;else if(key==L"--snapshot")o.snapshots.push_back(unsigned(std::stoul(value)));
        else if(key==L"--interpolated-snapshot")o.smoothSnapshots.push_back(std::stod(value));
        else if(key==L"--recordings-dir")o.recordingsDirectory=value;
        else if(key==L"--audio-wav")o.audioWav=value;
        else if(key==L"--asset-pack"){o.assetPack=value;o.live=true;o.paused=true;}
        else if(key==L"--track")o.track=unsigned(std::stoul(value));
        else if(key==L"--track-draft")o.trackDraft=value;
        else if(key==L"--steps")o.startupSteps=unsigned(std::stoul(value));
        else if(key==L"--start-tick")o.startTick=unsigned(std::stoul(value));else throw std::runtime_error("Unknown command-line option: "+utf8(key));
    }}catch(...){LocalFree(args);throw;}LocalFree(args);
    if((o.assetPack.empty()&&(o.chip.empty()||o.payload.empty()||((!o.live||o.headless)&&(o.inputs.empty()||o.reference.empty()))))||o.trace.empty()||o.report.empty())
        throw std::runtime_error("Use scripts/start-native-replay.ps1 to prepare the verified replay assets and trace");
    if(!o.trackDraft.empty()&&(o.assetPack.empty()||o.track!=0))throw std::runtime_error("A Little Ramp draft requires --asset-pack and track 0");
    return o;
}
bool canEditDraft(const Options& options){return !options.assetPack.empty()&&options.track==0;}
void report(const Options& o,const Scene* scene,const std::vector<ExportedFrame>& images,unsigned renderedFrames=0,
            const std::string& error={},const FrameTiming* timing=nullptr,const RenderCoverage& coverage={},
            const InterpolationCheck& smooth={},const std::vector<ExportedSmoothFrame>& smoothImages={}) {
    if(o.report.empty())return;
    std::filesystem::create_directories(o.report.parent_path());std::ofstream out(o.report);
    if(!out)throw std::runtime_error("Cannot write viewer verification report");
    out<<"{\n  \"status\":\""<<(error.empty()?"passed":"failed")<<"\",\n  \"traceMatched\":"<<(error.empty()&&o.assetPack.empty()&&(!o.live||o.headless)?"true":"false")
       <<",\n  \"capture_input\":"<<(o.assetPack.empty()?"true":"false")
       <<",\n  \"mode\":\""<<(o.live?"live":"replay")<<"\",\n  \"cpu_emulation\":false,\n  \"ticks\":"<<(scene?(o.live?scene->liveTicks():scene->frames().size()):0)
       <<",\n  \"mesh_vertices\":"<<(scene?scene->mesh().vertices.size():0)<<",\n  \"mesh_faces\":"<<(scene?scene->mesh().faces.size():0)
       <<",\n  \"side_mesh_faces\":"<<(scene?scene->sideFaceCount():0)
       <<",\n  \"mountain_shapes\":"<<(scene?scene->mountainShapeCount():0)
       <<",\n  \"mountain_placements\":"<<(scene?scene->mountainPlacementCount():0)
       <<",\n  \"background_compressed_bytes\":"<<(scene?scene->backgroundCompressedBytes():0)
       <<",\n  \"rendered_frames\":"<<(timing?timing->frames():renderedFrames)
       <<",\n  \"near_track_frames\":"<<coverage.nearFrames<<",\n  \"frames_with_edge_highlights\":"<<coverage.highlightFrames
       <<",\n  \"total_near_queue_entries\":"<<coverage.queueEntries<<",\n  \"total_near_fill_commands\":"<<coverage.fillCommands
       <<",\n  \"total_edge_highlight_commands\":"<<coverage.highlightCommands<<",\n  \"total_edge_highlight_pixels\":"<<coverage.highlightPixels
       <<",\n  \"snapshots\":[";
    for(unsigned n=0;n<images.size();++n){if(n)out<<',';const auto& e=images[n];out<<"\n    {\"tick\":"<<e.tick<<",\"path\":"<<jsonString(e.path.generic_string())
        <<",\"road_faces\":"<<e.statistics.roadFaces<<",\"side_faces\":"<<e.statistics.sideFaces
        <<",\"mountain_instances\":"<<e.statistics.mountainInstances<<",\"mountain_polygons\":"<<e.statistics.mountainPolygons
        <<",\"triangles\":"<<e.statistics.triangles<<",\"road_pixels\":"<<e.statistics.roadPixels
        <<",\"side_pixels\":"<<e.statistics.sidePixels<<",\"mountain_pixels\":"<<e.statistics.mountainPixels
        <<",\"near_queue_entries\":"<<e.statistics.nearQueueEntries<<",\"near_fill_commands\":"<<e.statistics.nearFillCommands
        <<",\"edge_highlight_commands\":"<<e.statistics.edgeHighlightCommands<<",\"edge_highlight_pixels\":"<<e.statistics.edgeHighlightPixels<<'}';}
    out<<"\n  ],\n  \"interpolation\":{\"target_fps\":"<<scr::runtime::presentationHz
       <<",\"physics_tick_seconds\":"<<scr::runtime::gameplayTickSeconds<<",\"rendered_samples\":"<<smooth.samples
       <<",\"changed_samples\":"<<smooth.changedSamples<<",\"exact_endpoints_checked\":"<<smooth.exactEndpoints
       <<",\"seek_samples_checked\":"<<smooth.seekSamples
       <<",\"elapsed_ms\":"<<smooth.milliseconds<<",\"snapshots\":[";
    for(unsigned n=0;n<smoothImages.size();++n){if(n)out<<',';const auto& image=smoothImages[n];
        out<<"{\"position\":"<<image.position<<",\"path\":"<<jsonString(image.path.generic_string())<<'}';}
    out<<"]}";if(o.live&&scene&&!scene->frames().empty())out<<",\n  \"live_recording\":"<<jsonString(scene->liveRecording().generic_string());
    if(timing){
        const auto& gaps=timing->total();
        out<<",\n  \"frame_timing\":{\"intervals\":"<<gaps.count<<",\"average_fps\":"<<gaps.fps()
           <<",\"average_ms\":"<<gaps.averageMs()<<",\"max_ms\":"<<gaps.longestMs<<",\"max_at_update\":"<<gaps.longestTick
           <<",\"slow_threshold_ms\":"<<gaps.slowMs<<",\"slow_frames\":"<<gaps.slow<<'}';
    }
    if(!o.trackDraft.empty())out<<",\n  \"track_draft\":"<<jsonString(utf8(o.trackDraft.wstring()));
    if(!error.empty())out<<",\n  \"error\":"<<jsonString(error);out<<"\n}\n";
}
HFONT makeFont(int size,int weight=FW_NORMAL){return CreateFontW(-size,0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");}
COLORREF rgb(unsigned r,unsigned g,unsigned b){return RGB(r,g,b);}
void exportAudio(const Scene& scene,const std::filesystem::path& path){
    const auto frames=std::uint64_t(scene.frames().size())*5760;
    if(frames>0x3fffffff-44)throw std::runtime_error("Audio export exceeds WAV size limit");
    std::filesystem::create_directories(path.parent_path());std::ofstream out(path,std::ios::binary);
    if(!out)throw std::runtime_error("Cannot create audio export");
    const auto word=[&](std::uint16_t v){out.put(char(v));out.put(char(v>>8));};
    const auto longword=[&](std::uint32_t v){word(std::uint16_t(v));word(std::uint16_t(v>>16));};
    out.write("RIFF",4);longword(std::uint32_t(frames*4+36));out.write("WAVEfmt ",8);longword(16);
    word(1);word(2);longword(48000);longword(192000);word(4);word(16);out.write("data",4);longword(std::uint32_t(frames*4));
    scr::runtime::GameAudio audio(scene.audioSeed());
    for(const auto& frame:scene.frames()){
        audio.submit(frame.audio);const auto pcm=audio.renderFrames(5760);for(auto sample:pcm)word(std::uint16_t(sample));
    }
    if(!out)throw std::runtime_error("Audio export write failed");
    const auto& stats=audio.statistics();std::ofstream report(path.string()+".json");
    report<<"{\"sample_rate\":48000,\"channels\":2,\"frames\":"<<stats.frames<<",\"vblanks\":"<<stats.vblanks
          <<",\"interrupts\":"<<stats.interrupts<<",\"effect_starts\":"<<stats.effectStarts
          <<",\"minimum_period\":"<<stats.minimumPeriod<<",\"maximum_period\":"<<stats.maximumPeriod<<",\"cpu_emulation\":false}\n";
}
void fill(HDC dc,RECT r,COLORREF color){auto brush=CreateSolidBrush(color);FillRect(dc,&r,brush);DeleteObject(brush);}
void text(HDC dc,RECT r,const std::wstring& value,HFONT font,COLORREF color,UINT flags=DT_LEFT|DT_SINGLELINE|DT_VCENTER){
    auto previous=SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,color);DrawTextW(dc,value.c_str(),int(value.size()),&r,flags);SelectObject(dc,previous);
}
void drawPixels(HDC dc,const RECT& area,const std::vector<std::uint32_t>& pixels,int rows=200){
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=320;info.bmiHeader.biHeight=-rows;
    info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;
    SetStretchBltMode(dc,COLORONCOLOR);
    StretchDIBits(dc,area.left,area.top,area.right-area.left,area.bottom-area.top,0,0,320,rows,pixels.data(),&info,DIB_RGB_COLORS,SRCCOPY);
}
struct DraftView {
    LittleRampDraft values;
    scr::runtime::NativeTrackPreview preview;
    scr::runtime::NativeStartupData race;
    scr::replay::LittleRampMap map;
    DraftView(const std::filesystem::path& pack,LittleRampDraft draft):values(draft),
        race(scr::replay::buildLittleRampDraft(pack,draft,&preview)),map(*race.memory,draft.layout){}
};
// Both tools refine a road between fixed ends. A drag is speculative until
// release. Only the final Apply enters the main editor's undo history.
struct PointEdit {
    struct Change {
        std::optional<LittleRampDraft> draft;
        ElevationStretch selection;
        std::vector<GridCell> points;
        std::optional<GridCell> lastMoved;
    };
    struct PointDrag {
        GridCell start;
        unsigned piece;
        std::vector<scr::replay::RoadMove> moves;
        std::unique_ptr<DraftView> preview;
        std::optional<ElevationStretch> selection;
        bool invalid{};
    };
    ElevationStretch shown{takeoffSegment};
    std::vector<GridCell> points;
    std::vector<Change> history;
    std::optional<PointDrag> drag;
    std::optional<GridCell> hover,lastMoved;
    std::unique_ptr<DraftView> preview;
    std::wstring error;
    const DraftView& current(const DraftView& original)const{return preview?*preview:original;}
    const DraftView& display(const DraftView& original)const{
        return drag&&drag->preview?*drag->preview:current(original);
    }
    const ElevationStretch& selection()const{return drag&&drag->selection?*drag->selection:shown;}
    bool hasPoint(GridCell cell)const{return std::find(points.begin(),points.end(),cell)!=points.end();}
    std::optional<unsigned> interior(const DraftView& original,std::optional<GridCell> cell)const{
        if(!cell)return {};
        const auto piece=current(original).map.at(cell->column,cell->row);
        if(!piece||!shown.contains(*piece)||*piece==shown.first()||*piece==shown.last())return {};
        return piece;
    }
    void remember(){
        history.push_back({preview?std::optional{preview->values}:std::nullopt,shown,points,lastMoved});
    }
    bool remove(GridCell cell){
        const auto point=std::find(points.begin(),points.end(),cell);
        if(point==points.end())return false;
        remember();
        points.erase(point);
        return true;
    }
    void stepBack(const std::filesystem::path& pack){
        auto& change=history.back();
        if(!change.draft)preview.reset();
        else if(!preview||!(preview->values==*change.draft))
            preview=std::make_unique<DraftView>(pack,*change.draft);
        shown=change.selection;
        points=std::move(change.points);
        lastMoved=change.lastMoved;
        history.pop_back();
    }
};
struct ReshapeEdit : PointEdit {
    // Suggested point destinations, or translations in Move stretch mode.
    std::vector<scr::replay::RoadMove> moves;
    GridCell grip{},delta{},start{};
    bool whole{},dragging{},invalid{};
    bool busy()const{return dragging||drag.has_value();}
};
struct DrawEdit : PointEdit {
    std::vector<GridCell> stroke;
    std::vector<scr::replay::RoadJoin> joins;
    std::size_t active{};
    bool dragging{};
    bool connected()const{return preview&&joins[active].cell==stroke.back();}
    bool ready()const{return !dragging&&!drag&&error.empty()&&connected();}
    void reject(const std::wstring& reason){
        preview.reset();
        joins.clear();
        error=reason;
    }
    std::optional<std::size_t> joinAt(std::optional<GridCell> cell)const{
        if(cell)for(std::size_t i=0;i<joins.size();++i)if(joins[i].cell==*cell)return i;
        return {};
    }
};
struct RoadEdit {
    RoadRun run{};
    std::string prefix,codes;
    scr::replay::RoadPath placed,path;
    std::unique_ptr<DraftView> preview;
    std::wstring error;
};
enum class EditAction {Draw,Reshape,MoveStretch,BuildRoad,ToJump,ToGrid,Left90,Left45,Straight,Right45,Right90,ClearRoad,RemovePiece,JoinRoad,
                       Takeoff,Landing,Previous,Next,PreviousPoint,NextPoint,Lower,Raise,Release,UnpinAll,
                       Smooth,Flatten,MoveStraight,Reset,Undo,Redo,TestDrive,TestJump,TestSection,Back,
                       GradientTool,Constant,Eased,StartDown,StartUp,EndDown,EndUp,Apply,Cancel,Count};
struct DraftEdit {ElevationStretch stretch;unsigned segment,point;LittleRampDraft values;};
enum class DriveMode {Practice,TestDrive,TestJump};
// A section is a temporary drive. Keep the paused Practice scene and the
// complete edit session, including any uncommitted points and local undo.
struct SectionDrive {
    scr::replay::SectionStart start;
    std::wstring label,approach;
    std::vector<std::wstring> locations;
    std::unique_ptr<Scene> paused;
    scr::runtime::FixedDriveClock clock;
    FrameTiming timing;
    std::unique_ptr<DraftView> editor;
    std::optional<DrawEdit> drawing;
    std::optional<ReshapeEdit> reshape;
};

// The two native edit controls follow driving order even when the graph
// runs right to left. Each preview starts from the same uncommitted draft.
struct GradientEdit {
    const LittleRampDraft before;
    Gradient mode=Gradient::Constant;
    std::array<LittleRampDraft::Point,2> ends;
    std::array<HWND,2> fields{};
    unsigned active=0;
    bool limited=false;
    const bool reversed;
    std::wstring error;

    GradientEdit(const DraftView& view,const ElevationStretch& stretch):before(view.values),
        ends{{{stretch.first(),0},{stretch.last(),scr::replay::lastPoint(stretch.last())}}},
        reversed(stretch.reversed(view.map)){}
    GradientEdit(const GradientEdit&)=delete;
    GradientEdit& operator=(const GradientEdit&)=delete;
    ~GradientEdit(){for(auto field:fields)if(field)DestroyWindow(field);}
    void create(HWND parent,HFONT font,const scr::replay::LittleRampMap& map){
        for(unsigned i=0;i<2;++i){
            const auto [s,p]=ends[i];
            const auto value=scr::replay::heightLabel(map.pieces[s].profile[p]);
            const auto field=CreateWindowExW(0,L"EDIT",value.c_str(),WS_CHILD|ES_CENTER|ES_AUTOHSCROLL,
                0,0,0,0,parent,HMENU(INT_PTR(101+i)),GetModuleHandleW(nullptr),nullptr);
            if(!field)throw std::runtime_error("Cannot open gradient heights");
            fields[i]=field;
            SendMessageW(field,WM_SETFONT,WPARAM(font),FALSE);
            SendMessageW(field,EM_SETLIMITTEXT,16,0);
            ShowWindow(field,SW_SHOWNA);
        }
    }
    void focus(unsigned i){
        active=i;
        SetFocus(fields[i]);
        SendMessageW(fields[i],EM_SETSEL,0,-1);
    }
    int fieldLeft(RECT client,unsigned i)const{
        return ((i==0)!=reversed)?32:client.right-32-188;
    }
    void layout(HWND parent)const{
        RECT client{};
        GetClientRect(parent,&client);
        for(unsigned i=0;i<2;++i)
            MoveWindow(fields[i],fieldLeft(client,i)+41,client.bottom-60,106,20,TRUE);
    }
    std::optional<double> read(unsigned i)const{
        wchar_t buffer[32]{};
        GetWindowTextW(fields[i],buffer,32);
        std::wstring input(buffer);
        if(input.find_first_not_of(L"0123456789.,")!=std::wstring::npos)return {};
        std::replace(input.begin(),input.end(),L',',L'.');
        std::wistringstream stream(input);
        double value{};
        if(!(stream>>value)||!stream.eof())return {};
        return value;
    }
    void step(unsigned i,double delta){
        const auto [s,p]=ends[i];
        const auto base=scr::replay::stockHeight(s,p);
        const auto offset=read(i).value_or(base+before.height(s,p))-base;
        const auto label=scr::replay::heightLabel(base+before.clampOffset(s,p,offset+delta));
        SetWindowTextW(fields[i],label.c_str());
        focus(i);
    }
};

void loadJumpTest(Scene& scene,const Options& options,const LittleRampDraft& values){
    const auto approach=values.forJumpTest();
    const auto jump=scr::replay::buildLittleRampDraft(options.assetPack,approach);
    scene.loadNativeState(*jump.memory,jump.payload,options.recordingsDirectory,approach.profileMode());
    // The first update on the approach diagonal gives about four seconds
    // of live control before takeoff. Step the real race, including its clock,
    // suspension and input recording, without presenting the preceding frames.
    std::istringstream recording(scr::replay::littleRampControls);
    const auto inputs=scr::state::replay::loadInputs(recording);
    const auto handoff=approach.layout.nativeIndex(scr::replay::jumpApproachSegment);
    // Each missing bottom square reaches the first bend eight updates
    // earlier. Trim straight-ahead throttle only, keeping the race clock.
    const auto trim=8*approach.layout.shortening();
    for(unsigned tick=0;tick<inputs.size();++tick){
        if(tick>=202-trim&&tick<202)continue;
        const auto& input=inputs[tick];
        if(input.quit||!scene.stepLive(input.controls)||scene.liveTerminal())break;
        const auto& frame=scene.frames().back();
        const auto& progress=frame.nearInputs.progress;
        if(frame.restarts)break;
        // The initial crane drop sets the off-track flag until release.
        if(progress.playerSegment==handoff&&!(progress.offTrackFlags&0x80)&&!progress.offRoadSide&&
           frame.pose.averageWheelVelocity&&frame.forwardSpeed>0&&frame.forwardSpeed<0x8000)return;
    }
    throw std::runtime_error("The recorded drive could not reach the jump on this draft. Use Test Drive to start from the grid.");
}
void loadLiveScene(Scene& scene,const Options& options,LittleRampDraft& applied,DriveMode mode=DriveMode::Practice){
    if(canEditDraft(options)){
        const auto values=options.trackDraft.empty()?applied:scr::replay::readLittleRampDraft(options.trackDraft);
        if(mode==DriveMode::TestJump)loadJumpTest(scene,options,values);
        else{
            auto draft=scr::replay::buildLittleRampDraft(options.assetPack,values);
            scene.loadNativeState(*draft.memory,draft.payload,options.recordingsDirectory,values.profileMode());
        }
        applied=values;
    }else if(options.assetPack.empty())scene.loadLive(options.chip,options.payload,options.recordingsDirectory);
    else scene.loadNative(options.assetPack,options.recordingsDirectory,options.track);
}
class Window {
public:
    Window(std::unique_ptr<Scene>& scene,const Options& options,LittleRampDraft applied={}):scene_(scene),options_(options),position_(std::min(options.startTick,unsigned(scene->frames().size()-1))),paused_(options.paused),interpolate_(options.interpolate),live_(options.live),applied_(applied){
        titleFont_=makeFont(22,FW_SEMIBOLD);bodyFont_=makeFont(15);smallFont_=makeFont(13);buttonFont_=makeFont(15,FW_SEMIBOLD);
        if(live_)audio_=std::make_unique<scr::runtime::WindowsAudioOutput>(scene_->audioSeed());
    }
    ~Window(){if(timer_)CloseHandle(timer_);DeleteObject(titleFont_);DeleteObject(bodyFont_);DeleteObject(smallFont_);DeleteObject(buttonFont_);}
    const FrameTiming& timing()const{return timing_;}
    int run(HINSTANCE instance,int show){
        WNDCLASSEXW wc{};wc.cbSize=sizeof(wc);wc.hInstance=instance;wc.lpfnWndProc=procedure;wc.lpszClassName=L"StuntCarRacerNativeReplay";
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hIcon=LoadIconW(nullptr,IDI_APPLICATION);RegisterClassExW(&wc);
        RECT rect{0,0,1024,800};AdjustWindowRect(&rect,WS_OVERLAPPEDWINDOW,FALSE);
        std::wstring title=live_?L"Stunt Car Racer — Native driving":L"Stunt Car Racer — Native replay";
        if(!options_.trackDraft.empty())title+=L" — "+options_.trackDraft.stem().wstring();
        auto window=CreateWindowExW(0,wc.lpszClassName,title.c_str(),WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,rect.right-rect.left,rect.bottom-rect.top,nullptr,nullptr,instance,this);
        if(!window)throw std::runtime_error("Cannot create the native replay window");
        // Keep fractional 60 Hz deadlines and skip missed slots after a stall.
        timer_=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_MODIFY_STATE|SYNCHRONIZE);
        if(!timer_)timer_=CreateWaitableTimerExW(nullptr,nullptr,0,TIMER_MODIFY_STATE|SYNCHRONIZE);
        if(!timer_)throw std::runtime_error("Cannot create replay presentation timer");
        last_=std::chrono::steady_clock::now();auto deadline=last_;
        const auto period=std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(1.0/scr::runtime::presentationHz));
        const auto arm=[&](){
            const auto remaining=std::chrono::duration<double>(deadline-std::chrono::steady_clock::now()).count();
            LARGE_INTEGER due{};due.QuadPart=-std::max<LONGLONG>(1,LONGLONG(std::ceil(remaining*10000000)));
            if(!SetWaitableTimer(timer_,&due,0,nullptr,nullptr,FALSE))throw std::runtime_error("Cannot arm replay presentation timer");
        };
        ShowWindow(window,show);UpdateWindow(window);arm();MSG msg{};
        for(;;){
            const auto wake=MsgWaitForMultipleObjectsEx(1,&timer_,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
            if(wake==WAIT_FAILED)throw std::runtime_error("Replay presentation wait failed");
            if(wake==WAIT_OBJECT_0){
                const auto now=std::chrono::steady_clock::now();const double delta=std::min(0.25,std::chrono::duration<double>(now-last_).count());last_=now;
                if(live_)updateLive(window,delta);
                else if(!paused_&&!dragging_){
                    position_+=delta*speeds_[speedIndex_]/scr::runtime::gameplayTickSeconds;
                    if(position_>=scene_->frames().size()-1){position_=double(scene_->frames().size()-1);paused_=true;}
                    presentFrame(window);
                }
                deadline+=period;
                const auto finished=std::chrono::steady_clock::now();
                if(deadline<=finished)deadline+=period*((finished-deadline)/period+1);
                arm();
            }
            while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
                if(msg.message==WM_QUIT)return int(msg.wParam);
                if(gradient_&&msg.message==WM_KEYDOWN&&(msg.hwnd==gradient_->fields[0]||msg.hwnd==gradient_->fields[1])
                        &&gradientKey(window,msg.wParam,msg.lParam))continue;
                TranslateMessage(&msg);DispatchMessageW(&msg);
            }
        }
    }
private:
    std::unique_ptr<Scene>& scene_;const Options& options_;double position_{};bool paused_{},dragging_{},wireframe_{},interpolate_{true},live_{};unsigned speedIndex_=1;
    LittleRampDraft applied_;
    ElevationStretch stretch_{takeoffSegment};
    unsigned selectedSegment_=takeoffSegment;
    unsigned selectedPoint_{};
    bool selecting_{},blockedExtension_{};
    scr::replay::LittleRampMapView mapView_;
    std::optional<unsigned> hoveredSegment_;
    std::optional<LittleRampDraft::Point> hoveredPoint_;
    std::optional<EditAction> hoveredTool_;
    std::optional<Corner> hoveredCorner_,draggingCorner_;
    std::unique_ptr<DraftView> editor_,cornerPreview_;
    std::unique_ptr<GradientEdit> gradient_;
    std::unique_ptr<RoadEdit> roadEdit_;
    std::optional<ReshapeEdit> reshape_;
    std::optional<DrawEdit> drawing_;
    std::optional<unsigned> pendingMove_;
    std::array<RECT,unsigned(EditAction::Count)> editButtons_{};
    std::vector<DraftEdit> undo_,redo_;
    RECT hillGraph_{};
    std::optional<LittleRampDraft> dragStart_;
    scr::replay::ElevationScale dragScale_;
    double dragCorrection_{};
    bool shapeStretch_{};
    DriveMode driveMode_=DriveMode::Practice;
    std::unique_ptr<SectionDrive> section_;
    bool releasePad_{};
    scr::runtime::WindowsDriveInput driveInput_;
    scr::runtime::PolledDrivePad drivePad_;
    scr::runtime::DriveInputLatch driveLatch_;
    scr::runtime::FixedDriveClock driveClock_;
    std::unique_ptr<scr::runtime::WindowsAudioOutput> audio_;
    bool muted_{};
    std::array<bool,256> keys_{};
    HANDLE timer_{};
    std::chrono::steady_clock::time_point last_=std::chrono::steady_clock::now();
    FrameTiming timing_;
    bool painted_{};
    HFONT titleFont_{},bodyFont_{},smallFont_{},buttonFont_{};RECT image_{},timeline_{};std::array<RECT,4> buttons_{};
    static constexpr double speeds_[4]{0.5,1,2,4};
    unsigned index() const{return live_?1:std::min(unsigned(position_),unsigned(scene_->frames().size()-1));}
    unsigned driveMask()const{
        const scr::runtime::DriveKeys keyboard{keys_['W']||keys_[VK_UP],keys_['S']||keys_[VK_DOWN],keys_['A']||keys_[VK_LEFT],keys_['D']||keys_[VK_RIGHT],keys_[VK_SPACE]};
        return scr::runtime::mapDriveControls(keyboard,releasePad_?scr::runtime::DrivePad{}:drivePad_.pad);
    }
    void resetLive(HWND window){
        driveLatch_.clear();keys_.fill(false);
        paused_=true;audio_->setPlaying(false);
        auto fresh=std::make_unique<Scene>();
        auto values=applied_;
        try{
            if(section_)section_->start.load(*fresh,options_.recordingsDirectory);
            else loadLiveScene(*fresh,options_,values,driveMode_);
        }
        catch(const std::exception& e){MessageBoxA(window,e.what(),"Cannot reset Practice",MB_ICONWARNING|MB_OK);return;}
        if(!(values==applied_)){undo_.clear();redo_.clear();}
        applied_=values;
        scene_.swap(fresh);
        startDrive();
    }
    void startDrive(){
        driveClock_.reset();driveLatch_.clear();keys_.fill(false);
        last_=std::chrono::steady_clock::now();timing_={};
        audio_->reset(scene_->audioSeed());
        if(section_||driveMode_==DriveMode::TestJump)audio_->submit(scene_->frames().back().audio);
        paused_=false;audio_->setPlaying(true);
    }
    bool canTestSection()const{
        if(!editor_||gradient_||roadEdit_||dragStart_||selecting_||draggingCorner_)return false;
        if(drawing_)return drawing_->ready();
        if(reshape_)return !reshape_->busy()&&!reshape_->invalid&&reshape_->shown.first()!=scr::replay::gapSegment;
        return stretch_.first()!=scr::replay::gapSegment;
    }
    void testSection(){
        if(!canTestSection())return;
        const PointEdit* preview=nullptr;
        if(drawing_)preview=&*drawing_;
        else if(reshape_)preview=&*reshape_;
        const auto& draft=preview?preview->current(*editor_):*editor_;
        const auto& span=preview?preview->shown:stretch_;
        const auto name=[&](unsigned s){return scr::replay::cellName(draft.map.pieces.at(s));};
        auto test=std::make_unique<SectionDrive>();
        test->start=scr::replay::prepareSectionStart(options_.assetPack,draft.values,span);
        auto fresh=std::make_unique<Scene>();
        test->start.load(*fresh,options_.recordingsDirectory);
        test->label=L"Test Section   ·   "+name(span.first());
        if(span.size()>1)test->label+=L" → "+name(span.last());
        const auto& layout=draft.values.layout;
        const auto start=fresh->frames().back().nearInputs.progress.playerSegment;
        test->approach=L"Rolling start at "+name(layout.pieceAt(start))+L"    ·    R  retry    ·    Esc  editor";
        // The lap clock has no meaningful start until the first crossing.
        // Label the live grid square instead, including across the lap seam.
        const auto runUp=(layout.nativeIndex(span.first())+layout.count()-start)%layout.count();
        for(unsigned i=0;i<layout.count();++i){
            const auto piece=layout.pieceAt(i);
            const auto stage=span.contains(piece)?L"In section":(i+layout.count()-start)%layout.count()<runUp?
                L"Approach":L"Past section";
            test->locations.push_back(std::wstring(stage)+L"   ·   "+name(piece));
        }
        test->paused=std::move(scene_);
        test->clock=driveClock_;
        test->timing=timing_;
        test->editor=std::move(editor_);
        test->drawing.swap(drawing_);
        test->reshape.swap(reshape_);
        section_=std::move(test);
        scene_=std::move(fresh);
        releasePad_=true;
        startDrive();
    }
    void editDraft(HWND window){
        if(!canEditDraft(options_))return;
        hoveredSegment_.reset();hoveredPoint_.reset();hoveredTool_.reset();hillGraph_={};blockedExtension_=false;
        paused_=true;driveLatch_.clear();keys_.fill(false);audio_->setPlaying(false);
        if(section_){
            scene_=std::move(section_->paused);
            editor_=std::move(section_->editor);
            drawing_.swap(section_->drawing);
            reshape_.swap(section_->reshape);
            driveClock_=section_->clock;
            timing_=section_->timing;
            timing_.interrupt();
            section_.reset();
            audio_->reset(scene_->audioSeed());
            audio_->submit(scene_->frames().back().audio);
            editButtons_.fill({});
            InvalidateRect(window,nullptr,FALSE);
            return;
        }
        try{editor_=std::make_unique<DraftView>(options_.assetPack,applied_);followLayout();}
        catch(const std::exception& e){MessageBoxA(window,e.what(),"Cannot open draft editor",MB_OK|MB_ICONWARNING);}
        InvalidateRect(window,nullptr,FALSE);
    }
    void followLayout(){
        const auto layout=editor_->values.layout;
        const auto active=[&](unsigned s){return layout.active(s)?s:layout.next(s);};
        ElevationStretch selection(active(stretch_.anchor()),layout);
        selection.extend(active(stretch_.tip()));
        stretch_=selection;
        if(!layout.active(selectedSegment_)){
            selectedSegment_=active(selectedSegment_);
            selectedPoint_=0;
        }
        hoveredSegment_.reset();
        hoveredPoint_.reset();
        hoveredCorner_.reset();
        blockedExtension_=false;
    }
    void selectPiece(unsigned segment,bool extend=false){
        blockedExtension_=extend&&!stretch_.extend(segment);
        if(blockedExtension_)return;
        hoveredPoint_.reset();
        if(!extend)stretch_=ElevationStretch(segment,editor_->values.layout);
        selectedSegment_=segment;
        selectedPoint_=elevationSegment(segment)?scr::replay::centrePoint(segment):0;
    }
    void selectPoint(LittleRampDraft::Point point){
        blockedExtension_=false;
        hoveredPoint_.reset();
        selectedSegment_=point.first;
        selectedPoint_=point.second;
    }
    std::optional<LittleRampDraft::Point> graphPoint(POINT mouse)const{
        if(!PtInRect(&hillGraph_,mouse)||editor_->map.pieces[selectedSegment_].profile.empty())return std::nullopt;
        return scr::replay::elevationPointAt(hillGraph_,editor_->map,stretch_,mouse.x);
    }
    bool interior(unsigned s)const{
        return stretch_.contains(s)&&s!=stretch_.first()&&s!=stretch_.last();
    }
    unsigned controlPoint()const{
        if(hoveredSegment_&&interior(*hoveredSegment_))return *hoveredSegment_;
        return interior(selectedSegment_)?selectedSegment_:stretch_.pieceAt(stretch_.size()/2);
    }
    void updateEditorHover(HWND window,POINT mouse){
        const auto point=graphPoint(mouse);
        const auto hit=mapView_.hit(editor_->map,mouse);
        const auto corner=mapView_.cornerAt(editor_->values.layout,mouse);
        std::optional<EditAction> tool;
        for(auto action:{EditAction::Smooth,EditAction::Flatten,EditAction::GradientTool,EditAction::MoveStraight,EditAction::Reshape,EditAction::TestSection})
            if(PtInRect(&editButtons_[unsigned(action)],mouse))tool=action;
        if(point!=hoveredPoint_||hit!=hoveredSegment_||tool!=hoveredTool_||corner!=hoveredCorner_){
            hoveredCorner_=corner;
            hoveredPoint_=point;
            hoveredSegment_=hit;
            hoveredTool_=tool;
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,window,0};
            TrackMouseEvent(&track);
            InvalidateRect(window,nullptr,FALSE);
        }
        if(corner||(hit&&interior(*hit)))SetCursor(LoadCursorW(nullptr,IDC_SIZEALL));
        else if(point&&elevationSegment(selectedSegment_))SetCursor(LoadCursorW(nullptr,IDC_SIZENS));
        else if(hit||std::any_of(editButtons_.begin(),editButtons_.end(),[&](const RECT& rect){return PtInRect(&rect,mouse);}))
            SetCursor(LoadCursorW(nullptr,IDC_HAND));
    }
    void preview(const LittleRampDraft& values){
        if(!(values==editor_->values))editor_=std::make_unique<DraftView>(options_.assetPack,values);
    }
    void recordEdit(const LittleRampDraft& before){
        if(before==editor_->values)return;
        undo_.push_back({stretch_,selectedSegment_,selectedPoint_,before});
        redo_.clear();
    }
    void finishCornerDrag(HWND window,bool place=false){
        if(place&&cornerPreview_){
            const auto before=editor_->values;
            editor_=std::move(cornerPreview_);
            recordEdit(before);
            followLayout();
        }
        cornerPreview_.reset();
        draggingCorner_.reset();
        hoveredCorner_.reset();
        if(GetCapture()==window)ReleaseCapture();
        InvalidateRect(window,nullptr,FALSE);
    }
    void dragCorner(HWND window,POINT mouse){
        const auto cell=mapView_.cellAt(mouse);
        const auto layout=editor_->values.layout;
        const auto target=cell?layout.destination(*draggingCorner_,*cell):std::nullopt;
        SetCursor(LoadCursorW(nullptr,target?IDC_SIZEALL:IDC_NO));
        // Keep the original selection and history intact until release.
        // Rebuild only when the pointer enters a different valid square.
        if(!target||*target==layout){
            if(!cornerPreview_)return;
            cornerPreview_.reset();
        }else{
            if(cornerPreview_&&cornerPreview_->values.layout==*target)return;
            auto next=editor_->values;
            next.layout=*target;
            try{cornerPreview_=std::make_unique<DraftView>(options_.assetPack,next);}
            catch(const std::exception& e){
                finishCornerDrag(window);
                MessageBoxA(window,e.what(),"Cannot move corner",MB_OK|MB_ICONWARNING);
            }
        }
        InvalidateRect(window,nullptr,FALSE);
    }
    void finishHillDrag(){
        if(!dragStart_)return;
        recordEdit(*dragStart_);
        dragStart_.reset();
    }
    void dragHill(HWND window,int y){
        try{
            auto next=*dragStart_;
            const auto height=dragScale_.heightAt(hillGraph_,y)+dragCorrection_;
            const auto offset=height-scr::replay::stockHeight(selectedSegment_,selectedPoint_);
            const auto value=next.clampOffset(selectedSegment_,selectedPoint_,offset);
            if(shapeStretch_)stretch_.shape(next,selectedSegment_,selectedPoint_,value);
            else if(value!=next.height(selectedSegment_,selectedPoint_))next.setHeight(selectedSegment_,selectedPoint_,value);
            preview(next);
        }catch(const std::exception& e){
            finishHillDrag();ReleaseCapture();
            MessageBoxA(window,e.what(),"Cannot adjust elevation",MB_OK|MB_ICONWARNING);
        }
        InvalidateRect(window,nullptr,FALSE);
    }
    void previewGradient(HWND window){
        auto& edit=*gradient_;
        InvalidateRect(window,nullptr,FALSE);
        edit.error.clear();
        double heights[2]{};
        for(unsigned i=0;i<2;++i){
            const auto [s,p]=edit.ends[i];
            const auto [low,high]=edit.before.centreLimits(s,p);
            const auto value=edit.read(i);
            if(!value||*value<low||*value>high){
                edit.error=std::wstring(i?L"End":L"Start")+L" height must be between "+
                    std::to_wstring(low)+L" and "+std::to_wstring(high)+L".";
                return;
            }
            heights[i]=std::round(*value*32)/32;
        }
        try{
            auto next=edit.before;
            edit.limited=stretch_.applyGradient(next,heights[0],heights[1],edit.mode);
            preview(next);
        }catch(const std::exception& e){
            const std::string reason=e.what();
            edit.error.assign(reason.begin(),reason.end());
        }
    }
    bool gradientKey(HWND window,WPARAM key,LPARAM flags){
        const bool control=GetKeyState(VK_CONTROL)<0;
        if(control&&key=='A')gradient_->focus(gradient_->active);
        else if(key==VK_UP||key==VK_DOWN){
            const double step=control?1.0/32:1;
            gradient_->step(gradient_->active,key==VK_UP?step:-step);
        }else if(key==VK_TAB)gradient_->focus(1-gradient_->active);
        else if(!control&&(key=='C'||key=='S'))editAction(window,key=='C'?EditAction::Constant:EditAction::Eased);
        else if(key==VK_RETURN||key==VK_ESCAPE){
            if(!(flags&0x40000000))editAction(window,key==VK_RETURN?EditAction::Apply:EditAction::Cancel);
        }else return false;
        return true;
    }
    void reshapeRoad(HWND window,unsigned grab,bool whole=false){
        auto& edit=reshape_.emplace();
        edit.whole=whole;
        edit.shown=stretch_;
        const auto& piece=editor_->map.pieces[grab];
        edit.grip={piece.column,piece.row};
        edit.moves=whole?scr::replay::roadMoves(editor_->map,stretch_):
                         scr::replay::pointMoves(editor_->map,stretch_,grab);
        hoveredSegment_.reset();hoveredPoint_.reset();hoveredCorner_.reset();hoveredTool_.reset();
        editButtons_.fill({});
        InvalidateRect(window,nullptr,FALSE);
    }
    void finishReshape(HWND window,bool apply){
        auto& edit=*reshape_;
        if(apply&&(!edit.preview||edit.invalid||edit.busy()||selecting_))return;
        if(apply){
            const auto before=editor_->values;
            editor_=std::move(edit.preview);
            recordEdit(before);
            unsigned i=0;
            while(i+1<stretch_.size()&&stretch_.pieceAt(i)!=selectedSegment_)++i;
            stretch_=edit.shown;
            if(edit.whole){
                selectedSegment_=stretch_.pieceAt(i);
                selectedPoint_=std::min(selectedPoint_,scr::replay::lastPoint(selectedSegment_));
            }else{
                const auto cell=*edit.lastMoved;
                selectedSegment_=editor_->map.at(cell.column,cell.row).value_or(stretch_.tip());
                selectedPoint_=scr::replay::centrePoint(selectedSegment_);
            }
        }
        reshape_.reset();
        selecting_=false;
        if(GetCapture()==window)ReleaseCapture();
        editButtons_.fill({});
        InvalidateRect(window,nullptr,FALSE);
    }
    void previewMove(HWND window,GridCell delta){
        auto& edit=*reshape_;
        if(delta==edit.delta)return;
        edit.delta=delta;
        edit.error.clear();
        edit.preview.reset();
        edit.shown=stretch_;
        edit.invalid=!(delta==GridCell{});
        for(const auto& move:edit.moves)if(move.offset==delta){
            try{
                const auto values=scr::replay::moveRoad(editor_->values,editor_->map,move);
                edit.preview=std::make_unique<DraftView>(options_.assetPack,values);
                const bool forward=stretch_.anchor()==stretch_.first();
                edit.shown=ElevationStretch(forward?move.first:move.last,values.layout);
                edit.shown.extend(forward?move.last:move.first);
                edit.invalid=false;
            }catch(const std::exception& e){
                const std::string reason=e.what();
                edit.error.assign(reason.begin(),reason.end());
            }
            break;
        }
        InvalidateRect(window,nullptr,FALSE);
    }
    void dragRoad(HWND window,POINT p,bool release){
        auto& edit=*reshape_;
        const auto cell=mapView_.cellAt(p);
        if(edit.drag){dragPoint(window,edit,cell,release);return;}
        if(cell)previewMove(window,{cell->column-edit.grip.column,cell->row-edit.grip.row});
        else previewMove(window,edit.start);
        SetCursor(LoadCursorW(nullptr,!cell||edit.invalid?IDC_NO:IDC_SIZEALL));
        if(release){
            if(edit.invalid)previewMove(window,edit.start);
            edit.dragging=false;
            ReleaseCapture();
            InvalidateRect(window,nullptr,FALSE);
        }
    }
    bool startDirectMove(HWND window,POINT mouse){
        if(!pendingMove_||!mapView_.cellAt(mouse)||mapView_.hit(editor_->map,mouse))return false;
        const auto grab=*pendingMove_;
        pendingMove_.reset();
        selecting_=false;
        reshapeRoad(window,grab);
        beginPoint(window,*reshape_,reshape_->grip,grab);
        return true;
    }
    void reshapeClick(HWND window,POINT mouse,bool shift){
        auto& edit=*reshape_;
        const auto cell=mapView_.cellAt(mouse);
        if(!cell||edit.busy())return;
        const auto& current=edit.current(*editor_);
        const auto hit=mapView_.hit(current.map,mouse);
        const GridCell delta{cell->column-edit.grip.column,cell->row-edit.grip.row};
        if(!shift&&!edit.whole){
            if(const auto piece=edit.interior(*editor_,cell)){
                beginPoint(window,edit,*cell,*piece);
                return;
            }
            if(hit&&edit.shown.contains(*hit)&&edit.shown.size()>=3)return;
        }
        if(!shift&&edit.whole&&hit&&edit.shown.contains(*hit)&&!edit.moves.empty()){
            edit.grip={cell->column-edit.delta.column,cell->row-edit.delta.row};
            edit.start=edit.delta;
            edit.dragging=true;
            SetCapture(window);
            InvalidateRect(window,nullptr,FALSE);
            return;
        }
        if(!shift&&!edit.moves.empty()&&((edit.whole&&delta==GridCell{})||std::any_of(edit.moves.begin(),edit.moves.end(),
            [&](auto& m){return m.offset==delta;}))){
            if(edit.whole)previewMove(window,delta);
            else{
                const auto grip=edit.grip;
                beginPoint(window,edit,grip,current.map.at(grip.column,grip.row).value());
                dragPoint(window,edit,cell,true);
            }
        }else if(!edit.preview&&edit.history.empty()&&hit&&elevationSegment(*hit)){
            selectPiece(*hit,shift);
            selecting_=true;
            edit.moves.clear();
            edit.shown=stretch_;
            SetCapture(window);
            InvalidateRect(window,nullptr,FALSE);
        }
    }
    void previewStroke(std::optional<std::size_t> cachedJoin={}){
        auto& edit=*drawing_;
        edit.error.clear();
        try{
            // Fit once per new grid square. Hover and click reuse those fits.
            if(!cachedJoin)edit.joins=scr::replay::roadJoins(editor_->values,editor_->map,edit.stroke);
            if(!edit.joins.empty()){
                edit.active=cachedJoin.value_or(0);
                const auto& road=edit.joins[edit.active].road;
                edit.shown=road.selection;
                if(!edit.preview||!(edit.preview->values==road.draft))
                    edit.preview=std::make_unique<DraftView>(options_.assetPack,road.draft);
                return;
            }
            edit.preview.reset();
            if(edit.stroke.size()<2)return;
            const auto end=edit.stroke.back();
            // Keep the fitter's specific explanation for a rejected finish.
            if(editor_->map.at(end.column,end.row))
                scr::replay::drawRoad(editor_->values,editor_->map,edit.stroke);
            edit.error=L"No join from here yet. Try a wider turn or drag back along the line.";
        }catch(const std::exception& e){
            const std::string reason=e.what();
            edit.reject(std::wstring(reason.begin(),reason.end()));
        }
    }
    void beginPoint(HWND window,PointEdit& edit,GridCell cell,unsigned piece){
        auto& drag=edit.drag.emplace();
        drag.start=cell;
        drag.piece=piece;
        edit.hover=cell;
        if(reshape_&&cell==reshape_->grip)drag.moves=std::move(reshape_->moves);
        if(drag.moves.empty())
            drag.moves=scr::replay::pointMoves(edit.current(*editor_).map,edit.shown,piece,edit.points);
        // A drawing must replace the old road. Reshape can return to it.
        if(drawing_&&!drag.moves.empty()){
            const auto run=drag.moves.front().run;
            const auto original=scr::replay::roadCodes(editor_->values.layout,run);
            drag.moves.erase(std::remove_if(drag.moves.begin(),drag.moves.end(),[&](const auto& move){
                return scr::replay::roadCodes(move.layout,run)==original;
            }),drag.moves.end());
        }
        // Pulling directly out of the selection already owns capture.
        // Recapturing sends WM_CAPTURECHANGED and cancels the new drag.
        if(GetCapture()!=window)SetCapture(window);
        InvalidateRect(window,nullptr,FALSE);
    }
    void previewPoint(PointEdit& edit,const scr::replay::RoadMove& move){
        auto& drag=*edit.drag;
        const auto& current=edit.current(*editor_);
        const auto& map=editor_->map;
        if(reshape_){
            // A return to an earlier route must restore the exact samples,
            // even if an intermediate bend had fewer strips or a tighter bank.
            const auto original=[&](RoadRun run){
                return scr::replay::roadCodes(move.layout,run)==scr::replay::roadCodes(map.layout,run);
            };
            if(original(RoadRun::ToGrid)&&original(RoadRun::ToJump)){
                drag.preview=std::make_unique<DraftView>(options_.assetPack,editor_->values);
                drag.selection=stretch_;
                return;
            }
            for(auto it=edit.history.rbegin();it!=edit.history.rend();++it){
                if(!it->draft||!(it->draft->layout==move.layout))continue;
                drag.preview=std::make_unique<DraftView>(options_.assetPack,*it->draft);
                drag.selection=it->selection;
                return;
            }
        }
        const auto draft=[&](){
            if(reshape_)
                return scr::replay::reshapeStretch(current.values,current.map,edit.shown,move,drag.piece,edit.points);
            // A drawing has no pre-existing grips. Fit the original grade.
            const auto endpoint=[&](GridCell c){return map.at(c.column,c.row).value();};
            ElevationStretch source(endpoint(drawing_->stroke.front()),map.layout);
            source.extend(endpoint(drawing_->stroke.back()));
            return scr::replay::reshapeStretch(editor_->values,map,source,move);
        };
        drag.preview=std::make_unique<DraftView>(options_.assetPack,draft());
        const bool forward=edit.shown.anchor()==edit.shown.first();
        drag.selection.emplace(forward?move.first:move.last,move.layout);
        drag.selection->extend(forward?move.last:move.first);
    }
    void dragPoint(HWND window,PointEdit& edit,std::optional<GridCell> cell,bool release){
        auto& drag=*edit.drag;
        if(!(cell==edit.hover)){
            edit.hover=cell;
            edit.error.clear();
            drag.preview.reset();
            drag.selection.reset();
            drag.invalid=!(cell==drag.start);
            if(cell&&drag.invalid)for(const auto& move:drag.moves){
                if(!(move.offset==GridCell{cell->column-drag.start.column,cell->row-drag.start.row}))continue;
                try{
                    previewPoint(edit,move);
                    drag.invalid=false;
                }catch(const std::exception& e){
                    const std::string reason=e.what();
                    edit.error.assign(reason.begin(),reason.end());
                }
                break;
            }
            InvalidateRect(window,nullptr,FALSE);
        }
        SetCursor(LoadCursorW(nullptr,drag.invalid?IDC_NO:IDC_SIZEALL));
        if(!release)return;
        if(cell&&!drag.invalid){
            const auto point=std::find(edit.points.begin(),edit.points.end(),drag.start);
            if(drag.preview||point==edit.points.end()){
                edit.remember();
                if(point==edit.points.end())edit.points.push_back(*cell);
                else *point=*cell;
                if(drag.preview){
                    edit.preview=std::move(drag.preview);
                    edit.shown=*drag.selection;
                    edit.lastMoved=cell;
                }
            }
        }
        if(reshape_){
            // A click focuses the point for a subsequent click on a blue
            // dot. A changed route needs fresh destinations on the next grab.
            reshape_->moves.clear();
            if(!drag.invalid&&cell==drag.start){
                reshape_->grip=drag.start;
                reshape_->moves=std::move(drag.moves);
            }
        }
        edit.drag.reset();
        edit.error.clear();
        ReleaseCapture();
        InvalidateRect(window,nullptr,FALSE);
    }
    void removePoint(HWND window,PointEdit& edit,POINT mouse){
        if(edit.drag)return;
        if(drawing_&&!drawing_->ready()){drawAction(window,EditAction::RemovePiece);return;}
        const auto cell=mapView_.cellAt(mouse);
        if(!cell)return;
        if(edit.remove(*cell)){
            if(reshape_)reshape_->moves.clear();
            InvalidateRect(window,nullptr,FALSE);
        }else if(drawing_&&edit.history.empty())drawAction(window,EditAction::RemovePiece);
    }
    void drawAction(HWND window,EditAction action){
        auto& edit=*drawing_;
        if((edit.dragging||edit.drag)&&action!=EditAction::Cancel)return;
        switch(action){
        case EditAction::Apply:
            if(!edit.ready())return;
            {
                const auto before=editor_->values;
                editor_=std::move(edit.preview);
                recordEdit(before);
                stretch_=edit.shown;
                selectedSegment_=stretch_.tip();
                selectedPoint_=scr::replay::centrePoint(selectedSegment_);
            }
            [[fallthrough]];
        case EditAction::Cancel:
            drawing_.reset();
            if(GetCapture()==window)ReleaseCapture();
            break;
        case EditAction::ClearRoad:drawing_.emplace();break;
        case EditAction::RemovePiece:
            if(!edit.history.empty()){
                edit.stepBack(options_.assetPack);
                break;
            }
            if(!edit.stroke.empty())edit.stroke.pop_back();
            previewStroke();
            break;
        default:return;
        }
        editButtons_.fill({});
        InvalidateRect(window,nullptr,FALSE);
    }
    void beginStroke(HWND window,POINT mouse){
        auto& edit=*drawing_;
        const auto cell=mapView_.cellAt(mouse);
        if(!cell||edit.drag||edit.dragging)return;
        if(edit.ready())if(const auto piece=edit.interior(*editor_,cell)){beginPoint(window,edit,*cell,*piece);return;}
        if(edit.ready()&&(*cell==edit.stroke.front()||*cell==edit.stroke.back()))return;
        const auto part=mapView_.hit(editor_->map,mouse);
        const bool resume=!edit.stroke.empty()&&edit.stroke.back()==*cell;
        if(const auto join=edit.joinAt(cell);join&&!resume&&!edit.connected()){
            // A paused stroke can finish with a single click on a marked
            // square, using the same interpolation as a continuous drag.
            scr::replay::extendStroke(edit.stroke,*cell);
            edit.hover=cell;
            previewStroke(join);
            InvalidateRect(window,nullptr,FALSE);
            return;
        }
        if(!resume&&(part||edit.stroke.empty()||edit.connected())){
            if(!part||!elevationSegment(*part)||*part==scr::replay::previousPiece(takeoffSegment)){
                if(!edit.preview)edit.error=L"Start on a teal road square away from the jump.";
                InvalidateRect(window,nullptr,FALSE);
                return;
            }
            edit.stroke.clear();
            edit.points.clear();
            edit.history.clear();
            edit.lastMoved.reset();
        }
        edit.dragging=true;
        edit.hover=cell;
        scr::replay::extendStroke(edit.stroke,*cell);
        previewStroke();
        SetCapture(window);
        InvalidateRect(window,nullptr,FALSE);
    }
    void traceStroke(HWND window,POINT mouse,bool release){
        auto& edit=*drawing_;
        const auto cell=mapView_.cellAt(mouse);
        if(edit.drag){dragPoint(window,edit,cell,release);return;}
        const auto join=edit.dragging||edit.connected()?std::nullopt:edit.joinAt(cell);
        if(cell)SetCursor(LoadCursorW(nullptr,edit.ready()&&edit.interior(*editor_,cell)?IDC_SIZEALL:join?IDC_HAND:IDC_CROSS));
        else for(auto rect:editButtons_)if(PtInRect(&rect,mouse))SetCursor(LoadCursorW(nullptr,IDC_HAND));
        if(!release&&cell==edit.hover)return;
        if(cell&&!edit.hover){
            TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,window,0};
            TrackMouseEvent(&track);
        }
        edit.hover=cell;
        if(edit.dragging&&cell&&!(edit.stroke.back()==*cell)){
            scr::replay::extendStroke(edit.stroke,*cell);
            previewStroke();
        }else if(!edit.dragging&&edit.preview&&!edit.connected()&&edit.active!=join.value_or(0)){
            previewStroke(join.value_or(0));
        }
        if(release&&edit.dragging){
            edit.dragging=false;
            ReleaseCapture();
            if(!cell)edit.reject(L"Stay inside the grid. Continue from the last square or clear the line.");
        }
        InvalidateRect(window,nullptr,FALSE);
    }
    void buildRoad(HWND window,RoadRun run,const std::string& prefix){
        try{
            const auto& source=editor_->values;
            auto edit=std::make_unique<RoadEdit>();
            edit->run=run;
            edit->prefix=prefix;
            edit->placed=scr::replay::traceRoad(source.layout,run,prefix);
            const auto join=scr::replay::joinRoad(source.layout,run,prefix);
            if(join){
                edit->codes=*join;
                edit->path=scr::replay::traceRoad(source.layout,run,*join);
                if(*join!=scr::replay::roadCodes(source.layout,run))
                    edit->preview=std::make_unique<DraftView>(options_.assetPack,scr::replay::replaceRoad(source,run,*join));
            }else edit->path=edit->placed;
            roadEdit_=std::move(edit);
            hoveredSegment_.reset();hoveredPoint_.reset();hoveredTool_.reset();hoveredCorner_.reset();
        }catch(const std::exception& e){
            if(!roadEdit_)throw;
            const std::string error=e.what();
            roadEdit_->error.assign(error.begin(),error.end());
        }
        InvalidateRect(window,nullptr,FALSE);
    }
    void roadAction(HWND window,EditAction action){
        auto& edit=*roadEdit_;
        auto next=edit.prefix;
        const auto run=edit.run;
        switch(action){
        case EditAction::Apply:
            if(!edit.preview)return;
            {
                const auto before=editor_->values;
                editor_=std::move(edit.preview);
                recordEdit(before);
                selectPiece(editor_->values.layout.next(run==RoadRun::ToJump?16:36));
            }
            [[fallthrough]];
        case EditAction::Cancel:
            roadEdit_.reset();
            editButtons_.fill({});
            InvalidateRect(window,nullptr,FALSE);
            return;
        case EditAction::ToJump:case EditAction::ToGrid:{
            const auto side=action==EditAction::ToJump?RoadRun::ToJump:RoadRun::ToGrid;
            buildRoad(window,side,scr::replay::roadCodes(editor_->values.layout,side));
            return;}
        case EditAction::ClearRoad:next.clear();break;
        case EditAction::RemovePiece:if(!next.empty())next.pop_back();break;
        case EditAction::JoinRoad:if(!edit.codes.empty())next=edit.codes;break;
        case EditAction::Straight:next+=edit.placed.heading%2?'D':'S';break;
        case EditAction::Left45:next+='l';break;
        case EditAction::Right45:next+='r';break;
        case EditAction::Left90:next+='L';break;
        case EditAction::Right90:next+='R';break;
        default:return;
        }
        buildRoad(window,run,next);
    }
    void roadClick(HWND window,POINT p){
        const auto cell=mapView_.cellAt(p);
        if(!cell)return;
        const auto& edit=*roadEdit_;
        for(const auto& tile:edit.path.tiles)if(tile.cell==*cell){
            // Cut at a placed piece or accept the suggestion up to a cell.
            const auto& codes=edit.codes.empty()?edit.prefix:edit.codes;
            buildRoad(window,edit.run,codes.substr(0,tile.step+(tile.step>=edit.prefix.size()?1:0)));
            return;
        }
    }
    void roadKey(HWND window,WPARAM key){
        switch(key){
        case VK_ESCAPE:roadAction(window,EditAction::Cancel);break;
        case VK_RETURN:roadAction(window,EditAction::Apply);break;
        case VK_DELETE:case VK_BACK:roadAction(window,EditAction::RemovePiece);break;
        case 'C':roadAction(window,EditAction::ClearRoad);break;
        case 'S':case VK_UP:roadAction(window,EditAction::Straight);break;
        case VK_LEFT:roadAction(window,GetKeyState(VK_SHIFT)<0?EditAction::Left90:EditAction::Left45);break;
        case VK_RIGHT:roadAction(window,GetKeyState(VK_SHIFT)<0?EditAction::Right90:EditAction::Right45);break;
        case 'J':roadAction(window,EditAction::JoinRoad);break;
        case VK_TAB:roadAction(window,roadEdit_->run==RoadRun::ToJump?EditAction::ToGrid:EditAction::ToJump);break;
        }
    }
    void editAction(HWND window,EditAction action,bool extend=false){
        if(dragStart_||selecting_||draggingCorner_)return;
        blockedExtension_=false;
        try{
            if(action==EditAction::TestSection){testSection();return;}
            if(drawing_){drawAction(window,action);return;}
            if(reshape_){
                if(action==EditAction::Apply||action==EditAction::Cancel){finishReshape(window,action==EditAction::Apply);return;}
                if(reshape_->busy())return;
                if(action==EditAction::RemovePiece&&!reshape_->history.empty()){
                    reshape_->stepBack(options_.assetPack);
                    reshape_->moves.clear();
                    InvalidateRect(window,nullptr,FALSE);
                    return;
                }
                if(reshape_->preview||!reshape_->history.empty())return;
                if(action==EditAction::MoveStretch){
                    reshapeRoad(window,stretch_.pieceAt(stretch_.size()/2),!reshape_->whole);
                    return;
                }
                if(action==EditAction::BuildRoad)finishReshape(window,false);
                else return;
            }
            if(roadEdit_){roadAction(window,action);return;}
            switch(action){
            case EditAction::Draw:
                drawing_.emplace();
                hoveredSegment_.reset();hoveredPoint_.reset();hoveredCorner_.reset();hoveredTool_.reset();
                editButtons_.fill({});
                break;
            case EditAction::Reshape:reshapeRoad(window,controlPoint());break;
            case EditAction::BuildRoad:{
                const auto& layout=editor_->values.layout;
                const auto index=layout.nativeIndex(selectedSegment_);
                const auto run=index>=layout.nativeIndex(16)&&index<layout.nativeIndex(landingSegment)?
                    RoadRun::ToJump:RoadRun::ToGrid;
                buildRoad(window,run,scr::replay::roadCodes(layout,run));
                break;}
            case EditAction::GradientTool:{
                if(!elevationSegment(selectedSegment_)||gradient_)break;
                auto edit=std::make_unique<GradientEdit>(*editor_,stretch_);
                edit->create(window,buttonFont_,editor_->map);
                gradient_=std::move(edit);
                hoveredPoint_.reset();hoveredTool_.reset();hoveredSegment_.reset();hoveredCorner_.reset();
                editButtons_.fill({});
                gradient_->layout(window);
                previewGradient(window);
                gradient_->focus(0);
                break;}
            case EditAction::Constant:case EditAction::Eased:
                gradient_->mode=action==EditAction::Constant?Gradient::Constant:Gradient::Smooth;
                previewGradient(window);
                break;
            case EditAction::StartDown:case EditAction::StartUp:case EditAction::EndDown:case EditAction::EndUp:
                gradient_->step(action==EditAction::EndDown||action==EditAction::EndUp?1:0,
                                action==EditAction::StartDown||action==EditAction::EndDown?-1:1);
                break;
            case EditAction::Apply:case EditAction::Cancel:
                if(action==EditAction::Apply){
                    if(!gradient_->error.empty())break;
                    recordEdit(gradient_->before);
                }else preview(gradient_->before);
                gradient_.reset();
                editButtons_.fill({});
                SetFocus(window);
                break;
            case EditAction::Takeoff:selectPiece(takeoffSegment);break;
            case EditAction::Landing:selectPiece(landingSegment);break;
            case EditAction::MoveStraight:{
                const auto before=editor_->values;
                auto next=before;
                if(before.layout.moved())scr::replay::restoreRoad(next);
                else next.layout={1,0};
                preview(next);
                recordEdit(before);
                followLayout();
                break;}
            case EditAction::Previous:case EditAction::Next:{
                const auto layout=editor_->values.layout;
                const auto from=extend?stretch_.tip():selectedSegment_;
                selectPiece(action==EditAction::Previous?layout.previous(from):layout.next(from),extend);
                break;}
            case EditAction::PreviousPoint:case EditAction::NextPoint:{
                if(!elevationSegment(selectedSegment_))break;
                const auto count=stretch_.lastIndex()+1;
                const auto index=stretch_.indexOf(editor_->map,selectedSegment_,selectedPoint_);
                const auto step=action==EditAction::NextPoint?1:count-1;
                selectPoint(stretch_.pointAt(editor_->map,(index+step)%count));
                break;}
            case EditAction::Lower:case EditAction::Raise:case EditAction::Reset:
            case EditAction::Release:case EditAction::UnpinAll:case EditAction::Smooth:case EditAction::Flatten:{
                if(!editableSegment(selectedSegment_))break;
                const auto before=editor_->values;
                auto next=before;
                const bool profile=elevationSegment(selectedSegment_);
                if(action==EditAction::Reset)stretch_.reset(next);
                else if(action==EditAction::Smooth)stretch_.smooth(next);
                else if(action==EditAction::Flatten)stretch_.flatten(next);
                else if(action==EditAction::UnpinAll)stretch_.unpinAll(next);
                else if(action==EditAction::Release){
                    if(profile)next.release(selectedSegment_,selectedPoint_);
                }else{
                    double step=1;
                    if(profile&&GetKeyState(VK_CONTROL)>=0)step=scr::replay::hillStepHeight;
                    else if(profile&&GetKeyState(VK_SHIFT)<0)step=1.0/32;
                    const auto value=before.height(selectedSegment_,selectedPoint_)+(action==EditAction::Raise?step:-step);
                    next.setHeight(selectedSegment_,selectedPoint_,profile?next.clampOffset(selectedSegment_,selectedPoint_,value):
                                   std::clamp(value,0.0,double(scr::replay::maximumRampSteps)));
                }
                preview(next);
                recordEdit(before);
                break;}
            case EditAction::Undo:case EditAction::Redo:{
                const bool undo=action==EditAction::Undo;
                auto& from=undo?undo_:redo_;
                if(from.empty())break;
                const auto& edit=from.back();
                // A move can replace the selected piece IDs. Keep a valid
                // selection for each layout when travelling through history.
                const bool sameLayout=editor_->values.layout==edit.values.layout;
                DraftEdit reverse{sameLayout?edit.stretch:stretch_,sameLayout?edit.segment:selectedSegment_,
                                  sameLayout?edit.point:selectedPoint_,editor_->values};
                preview(edit.values);
                stretch_=edit.stretch;
                hoveredPoint_.reset();
                selectedSegment_=edit.segment;
                selectedPoint_=edit.point;
                (undo?redo_:undo_).push_back(std::move(reverse));
                from.pop_back();
                followLayout();
                break;}
            case EditAction::TestDrive:case EditAction::TestJump:{
                const auto& draft=*editor_;
                const bool jump=action==EditAction::TestJump;
                auto fresh=std::make_unique<Scene>();
                if(jump)loadJumpTest(*fresh,options_,draft.values);
                else fresh->loadNativeState(*draft.race.memory,draft.race.payload,options_.recordingsDirectory,draft.values.profileMode());
                const bool save=!options_.trackDraft.empty()&&!(draft.values==applied_);
                if(save)scr::replay::saveLittleRampDraft(options_.trackDraft,applied_,draft.values);
                applied_=draft.values;
                scene_.swap(fresh);
                driveMode_=jump?DriveMode::TestJump:DriveMode::TestDrive;
                editor_.reset();releasePad_=true;startDrive();
                break;}
            case EditAction::Back:
                if(!(editor_->values==applied_)){undo_.clear();redo_.clear();}
                editor_.reset();break;
            default:break;
            }
        }catch(const std::exception& e){MessageBoxA(window,e.what(),"Little Ramp editor",MB_OK|MB_ICONWARNING);}
        if(paused_)InvalidateRect(window,nullptr,FALSE);
    }
    void updateLive(HWND window,double elapsed){
        const auto previousPad=drivePad_.pad;drivePad_=driveInput_.poll();const bool focused=GetForegroundWindow()==window;
        const auto pressed=previousPad.connected?(drivePad_.pad.buttons&~previousPad.buttons):0;
        if(releasePad_&&!scr::runtime::mapDriveControls({},drivePad_.pad))releasePad_=false;
        if(drivePad_.disconnected){paused_=true;driveLatch_.clear();keys_.fill(false);}
        if(editor_){
            if(focused&&(pressed&XINPUT_GAMEPAD_START)&&canTestSection()){
                editAction(window,EditAction::TestSection);
                return;
            }
            if(drawing_){
                if(focused&&(pressed&XINPUT_GAMEPAD_B))drawAction(window,EditAction::Cancel);
                else if(focused&&(pressed&XINPUT_GAMEPAD_A))drawAction(window,EditAction::Apply);
                return;
            }
            if(reshape_){
                if(focused&&(pressed&XINPUT_GAMEPAD_B))finishReshape(window,false);
                else if(focused&&(pressed&XINPUT_GAMEPAD_A))finishReshape(window,true);
                return;
            }
            if(roadEdit_){
                if(focused&&(pressed&XINPUT_GAMEPAD_B))roadAction(window,EditAction::Cancel);
                return;
            }
            if(gradient_){
                if(focused){
                    if(pressed&XINPUT_GAMEPAD_B)editAction(window,EditAction::Cancel);
                    else if(pressed&XINPUT_GAMEPAD_A)editAction(window,EditAction::Apply);
                    else if(pressed&XINPUT_GAMEPAD_X)editAction(window,gradient_->mode==Gradient::Constant?EditAction::Eased:EditAction::Constant);
                    else if(pressed&(XINPUT_GAMEPAD_DPAD_LEFT|XINPUT_GAMEPAD_DPAD_RIGHT))gradient_->focus(1-gradient_->active);
                    else if(pressed&XINPUT_GAMEPAD_DPAD_UP)gradient_->step(gradient_->active,1);
                    else if(pressed&XINPUT_GAMEPAD_DPAD_DOWN)gradient_->step(gradient_->active,-1);
                }
                return;
            }
            if(focused){
                if(pressed&XINPUT_GAMEPAD_LEFT_THUMB)editAction(window,EditAction::MoveStraight);
                else if(pressed&XINPUT_GAMEPAD_RIGHT_THUMB)editAction(window,EditAction::GradientTool);
                else if(pressed&XINPUT_GAMEPAD_DPAD_UP)editAction(window,elevationSegment(selectedSegment_)?EditAction::PreviousPoint:EditAction::Takeoff);
                else if(pressed&XINPUT_GAMEPAD_DPAD_DOWN)editAction(window,elevationSegment(selectedSegment_)?EditAction::NextPoint:EditAction::Landing);
                else if(pressed&XINPUT_GAMEPAD_DPAD_LEFT)editAction(window,EditAction::Lower);
                else if(pressed&XINPUT_GAMEPAD_DPAD_RIGHT)editAction(window,EditAction::Raise);
                else if(pressed&XINPUT_GAMEPAD_LEFT_SHOULDER)editAction(window,EditAction::Previous,(drivePad_.pad.buttons&XINPUT_GAMEPAD_Y)!=0);
                else if(pressed&XINPUT_GAMEPAD_RIGHT_SHOULDER)editAction(window,EditAction::Next,(drivePad_.pad.buttons&XINPUT_GAMEPAD_Y)!=0);
                else if(pressed&XINPUT_GAMEPAD_A)editAction(window,EditAction::TestDrive);
                else if(pressed&XINPUT_GAMEPAD_X)editAction(window,EditAction::TestJump);
                else if(pressed&XINPUT_GAMEPAD_B)editAction(window,EditAction::Back);
            }
            if(previousPad.connected!=drivePad_.pad.connected)InvalidateRect(window,nullptr,FALSE);
            return;
        }
        if(focused&&canEditDraft(options_)&&(pressed&XINPUT_GAMEPAD_Y)){editDraft(window);return;}
        if(focused&&drivePad_.resetPressed)resetLive(window);else if(focused&&drivePad_.pausePressed)toggle();
        if(!paused_&&focused){
            driveLatch_.sample(driveMask());const auto steps=driveClock_.advance(elapsed);
            for(unsigned n=0;n<steps;++n){
                if(!scene_->stepLive(driveLatch_.consume())){paused_=true;break;}
                audio_->submit(scene_->frames().back().audio);
                if(scene_->liveTerminal()){paused_=true;break;}
            }
            presentFrame(window);
        }else{
            if(!focused)timing_.interrupt();
            if(previousPad.connected!=drivePad_.pad.connected||drivePad_.pausePressed||drivePad_.resetPressed)
                InvalidateRect(window,nullptr,FALSE);
        }
        audio_->setPlaying(!paused_&&focused);
    }
    void layout(int width,int height){
        const int availableHeight=std::max(200,height-190);
        const auto layout=scr::runtime::fitPresentationImage(320,200,std::max(1,width-48),availableHeight);
        const int w=layout.width,h=layout.height;const int x=24+layout.x,y=76+layout.y;
        image_={x,y,x+w,y+h};const int bottom=std::max(y+h+20,height-98);
        timeline_={32,bottom+8,width-32,bottom+24};
        for(unsigned n=0;n<buttons_.size();++n)buttons_[n]={32+int(n)*108,bottom+38,128+int(n)*108,bottom+72};
    }
    std::wstring time(const scr::runtime::RaceFrame& frame)const{
        std::wostringstream s;s<<std::hex<<std::setfill(L'0')<<std::setw(2)<<unsigned(frame.minutes)<<L":"<<std::setw(2)<<unsigned(frame.seconds)<<L"."<<std::setw(2)<<unsigned(frame.subseconds);return s.str();
    }
    // Only the presentation timer owns a frame. Window exposure, resizing
    // and editor controls can all paint without advancing the driving clock.
    void presentFrame(HWND window){
        if(IsIconic(window)||!IsWindowVisible(window)){timing_.interrupt();return;}
        painted_=false;
        InvalidateRect(window,nullptr,FALSE);
        UpdateWindow(window);
        if(painted_)timing_.presented(FrameTiming::Clock::now(),live_?scene_->liveTicks():index());
    }
    void paint(HWND window){
        PAINTSTRUCT ps{};auto target=BeginPaint(window,&ps);RECT client{};GetClientRect(window,&client);layout(client.right,client.bottom);
        auto dc=CreateCompatibleDC(target);auto bitmap=CreateCompatibleBitmap(target,std::max(1L,client.right),std::max(1L,client.bottom));auto oldBitmap=SelectObject(dc,bitmap);
        fill(dc,client,rgb(16,20,25));fill(dc,{0,0,client.right,64},rgb(23,29,36));fill(dc,{0,63,client.right,65},rgb(48,56,65));
        if(editor_)paintEditor(dc,client);else paintRace(dc,client);
        painted_=BitBlt(target,0,0,client.right,client.bottom,dc,0,0,SRCCOPY)!=FALSE;
        SelectObject(dc,oldBitmap);DeleteObject(bitmap);DeleteDC(dc);EndPaint(window,&ps);
    }
    void paintRace(HDC dc,RECT client){
        const bool jump=!section_&&driveMode_==DriveMode::TestJump;
        const auto title=jump?L"Little Ramp  /  Test Jump":L"STUNT CAR RACER";
        text(dc,{30,9,client.right-320,39},section_?section_->label:title,titleFont_,rgb(244,232,213));
        const auto subtitle=live_?(interpolate_?L"Live driving  ·  60 Hz target  ·  Physics 8.33 Hz":L"Live driving  ·  Exact ticks  ·  Physics 8.33 Hz"):(interpolate_?L"60 Hz target  ·  Verified physics 8.33 Hz":L"Exact ticks  ·  Verified physics 8.33 Hz");
        const auto status=jump?L"Rolling start at E10    ·    R  retry jump    ·    Esc  editor":subtitle;
        text(dc,{31,37,client.right-322,58},section_?section_->approach:status,smallFont_,rgb(158,175,186));
        const auto& frame=scene_->frames()[index()];std::wostringstream right;
        const auto segment=frame.nearInputs.progress.playerSegment;
        if(section_&&segment<section_->locations.size())right<<section_->locations[segment];
        else right<<L"Lap "<<std::max(1u,std::min(3u,unsigned(frame.lapCounter)))<<L" / 3     "<<time(frame);
        text(dc,{client.right-320,10,client.right-30,43},right.str(),bodyFont_,rgb(214,224,229),DT_RIGHT|DT_SINGLELINE|DT_VCENTER);
        std::wostringstream performance;
        const auto& gaps=timing_.recent();
        if(paused_){
            const auto& drive=timing_.total();
            performance<<L"Paused";
            if(drive.count)performance<<std::fixed<<std::setprecision(1)<<L"   ·   "<<drive.longestMs
                                      <<L" ms peak   ·   "<<drive.slow<<L" slow";
        }else if(!gaps.count)performance<<L"— FPS";
        else performance<<std::fixed<<std::setprecision(0)<<gaps.fps()<<L" FPS   ·   "
                        <<std::setprecision(1)<<gaps.averageMs()<<L" ms avg   ·   "<<gaps.longestMs<<L" ms max";
        text(dc,{client.right-316,37,client.right-30,58},performance.str(),smallFont_,
             !paused_&&gaps.slow?rgb(255,186,96):rgb(158,175,186),DT_RIGHT|DT_SINGLELINE|DT_VCENTER);
        const auto& pixels=live_?scene_->renderLive(driveClock_.fraction(),wireframe_,interpolate_):(interpolate_?scene_->renderInterpolated(position_,wireframe_):scene_->render(index(),wireframe_));
        drawPixels(dc,image_,pixels);
        if(frame.action==2){
            RECT overlay{image_.left+image_.right/2-image_.left/2-140,image_.top+26,image_.left+image_.right/2-image_.left/2+140,image_.top+72};
            fill(dc,overlay,rgb(22,27,32));text(dc,overlay,L"RACE COMPLETE",buttonFont_,rgb(246,220,151),DT_CENTER|DT_SINGLELINE|DT_VCENTER);
        }
        if(live_)text(dc,{32,timeline_.top-5,client.right-32,timeline_.bottom+8},drivePad_.pad.connected?L"Xbox controller connected  ·  Stick / D-pad steer  ·  RT gas  ·  LT brake  ·  A boost":L"Keyboard ready  ·  Arrows / WASD drive  ·  SPACE boost  ·  Xbox controller: disconnected",smallFont_,rgb(182,199,205));
        else{
            fill(dc,timeline_,rgb(47,57,68));RECT progress=timeline_;progress.right=progress.left+int((progress.right-progress.left)*position_/double(scene_->frames().size()-1));fill(dc,progress,rgb(187,84,61));
            const int marker=progress.right;fill(dc,{marker-2,timeline_.top-3,marker+3,timeline_.bottom+3},rgb(247,225,196));
        }
        const auto resetLabel=section_?L"Retry":jump?L"Retry Jump":live_?L"Reset":L"Restart";
        const std::array<std::wstring,4> labels{paused_?(live_?L"Drive":L"Play"):L"Pause",resetLabel,live_?(interpolate_?L"Smooth":L"Exact ticks"):L"Step",live_?L"Edit Draft":std::array<std::wstring,4>{L"0.5×",L"1×",L"2×",L"4×"}[speedIndex_]};
        for(unsigned n=0;n<(live_&&!canEditDraft(options_)?3u:4u);++n){fill(dc,buttons_[n],n==0?rgb(150,62,46):rgb(38,47,57));text(dc,buttons_[n],labels[n],buttonFont_,rgb(237,234,226),DT_CENTER|DT_SINGLELINE|DT_VCENTER);}
        std::wostringstream details;if(live_){
            const auto error=audio_->error();
            details<<L"Update "<<scene_->liveTicks()<<L"   ·   "<<(error.empty()?(muted_?L"Muted":L"Sound on"):L"Audio unavailable");
        }else details<<L"Update "<<index()+1<<L" / "<<scene_->frames().size()<<L"   ·   "<<frame.restarts<<L" restarts";
        text(dc,{480,buttons_[0].top,client.right-32,buttons_[0].bottom},details.str(),smallFont_,rgb(157,175,188),DT_RIGHT|DT_SINGLELINE|DT_VCENTER);
        const auto hints=section_?L"Temporary drive   ·   ESC / E / controller Y   return to editor     P   pause     R   retry section":
            jump?L"ESC / E / controller Y   return to editor     P   pause     R   retry jump":
            driveMode_==DriveMode::TestDrive?L"ESC / E / controller Y   return to editor     P   pause     R   reset":
            canEditDraft(options_)?L"E / controller Y   edit draft     P   pause     R   reset     M   mute     I   smooth     F2   wireframe":
            live_?L"ARROWS / WASD drive    SPACE boost    P pause    R reset    M mute    I smooth    F2 wireframe":L"SPACE play / pause     ← → step     HOME restart     I interpolation     W wireframe";
        text(dc,{32,client.bottom-24,client.right-32,client.bottom-5},hints,smallFont_,rgb(120,140,153));
    }
    void paintElevationHeading(HDC dc,RECT heading,COLORREF colour,COLORREF muted){
        const auto& map=editor_->map;
        const auto& piece=map.pieces[selectedSegment_];
        const auto [leftEnd,rightEnd]=stretch_.profileEnds(map);
        const auto label=[&](scr::replay::ProfileEnd end,bool left,bool compact){
            std::wostringstream out;
            if(stretch_.size()==1&&piece.vertical())out<<(left?L"Top ":L"Bottom ");
            const bool lip=end.neighbour==scr::replay::gapSegment;
            out<<(lip?L"Gap ":compact?L"#":L"Piece ")<<map.layout.number(end.neighbour);
            out<<(lip?L"  ·  Lip ":compact?L" · H":L"  ·  Height ")<<scr::replay::heightLabel(end.height);
            return out.str();
        };
        const auto width=[&](const std::wstring& value,HFONT font){
            SIZE size{};
            const auto old=SelectObject(dc,font);
            GetTextExtentPoint32W(dc,value.c_str(),int(value.size()),&size);
            SelectObject(dc,old);
            return size.cx;
        };
        // Keep both endpoints visible first, then fit a direction cue between them.
        for(bool compact:{false,true}){
            const auto font=compact?smallFont_:buttonFont_;
            const auto left=label(leftEnd,true,compact),right=label(rightEnd,false,compact);
            RECT middle=heading;
            middle.left+=width(left,font)+10;
            middle.right-=width(right,font)+10;
            if(!compact&&middle.left>middle.right)continue;
            text(dc,heading,left,font,colour);
            text(dc,heading,right,font,colour,DT_RIGHT|DT_SINGLELINE|DT_VCENTER);
            std::wstring direction=L"Driving direction";
            if(stretch_.size()>1)
                direction=L"Pieces "+std::to_wstring(map.layout.number(stretch_.first()))+L"–"+std::to_wstring(map.layout.number(stretch_.last()));
            direction=stretch_.reversed(map)?L"←  "+direction:direction+L"  →";
            if(middle.right-middle.left>=width(direction,smallFont_))
                text(dc,middle,direction,smallFont_,muted,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
            break;
        }
    }
    void editButton(HDC dc,EditAction action,RECT rect,const std::wstring& label,bool selected=false,bool enabled=true){
        editButtons_[unsigned(action)]=enabled?rect:RECT{};
        fill(dc,rect,selected?rgb(150,62,46):rgb(44,54,65));
        const bool narrowRamp=(action==EditAction::Takeoff||action==EditAction::Landing)&&rect.right-rect.left<96;
        text(dc,rect,label,narrowRamp?smallFont_:buttonFont_,enabled?rgb(237,234,226):rgb(128,143,155),DT_CENTER|DT_SINGLELINE|DT_VCENTER);
    }
    void paintPointDrag(HDC dc,const PointEdit& edit){
        const auto& drag=*edit.drag;
        const auto grip=drag.start,target=edit.hover.value_or(grip);
        mapView_.drawMoves(dc,edit.current(*editor_).map,edit.shown,drag.moves,grip,
                           {target.column-grip.column,target.row-grip.row},drag.invalid,false);
        if(drag.moves.empty())mapView_.drawControls(dc,edit.points,grip,{});
        else mapView_.drawControls(dc,edit.points,{},grip);
    }
    void paintDrawing(HDC dc,RECT client){
        const auto& edit=*drawing_;
        const auto& drag=edit.drag;
        const bool ready=edit.ready(),empty=edit.stroke.empty(),invalid=drag?drag->invalid:!edit.error.empty();
        const auto* join=edit.preview?&edit.joins[edit.active]:nullptr;
        const bool suggesting=join&&!edit.connected();
        const auto& shown=edit.display(*editor_);
        const auto* selection=join?&edit.selection():nullptr;
        const auto ink=rgb(237,234,226),muted=rgb(167,184,196),gold=rgb(255,186,96),teal=rgb(99,207,192);
        const int right=client.right-32,top=102,left=44;
        const int cell=std::max(1L,std::min(client.right-416,client.bottom-176)/16);
        const int side=cell*16,split=left+side+32;
        const auto centre=DT_CENTER|DT_VCENTER|DT_SINGLELINE;
        const auto name=[](GridCell c){return std::wstring(1,wchar_t(L'A'+c.column))+std::to_wstring(c.row+1);};
        text(dc,{30,7,right-260,40},L"Draw road",titleFont_,ink);
        std::wstring status=L"Little Ramp   ·   ";
        if(empty)status+=L"Drag from road to road";
        else{
            status+=name(edit.stroke.front())+L"  →  "+name(edit.stroke.back())+L"    ·    ";
            const auto count=edit.points.size()+(drag&&!drag->invalid&&!edit.hasPoint(drag->start));
            if(count)status+=std::to_wstring(count)+(count==1?L" control point":L" control points");
            else status+=std::to_wstring(edit.stroke.size())+L" squares";
        }
        text(dc,{32,35,right-399,60},status,smallFont_,muted,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);
        editButton(dc,EditAction::TestSection,{right-388,14,right-246,51},L"Test Section  (T)",false,canTestSection());
        editButton(dc,EditAction::Apply,{right-238,14,right-104,51},L"Apply road",ready,ready);
        editButton(dc,EditAction::Cancel,{right-96,14,right,51},L"Cancel");

        for(int i=0;i<16;++i){
            const int x=left+i*cell,y=top+i*cell;
            text(dc,{x,top-26,x+cell,top-2},std::wstring(1,wchar_t(L'A'+i)),smallFont_,
                 edit.hover&&edit.hover->column==i?gold:muted,centre);
            text(dc,{6,y,left-6,y+cell},std::to_wstring(i+1),smallFont_,
                 edit.hover&&edit.hover->row==i?gold:muted,centre);
        }
        mapView_.draw(dc,{left,top,left+side,top+side},shown.map,selection,
                      scr::replay::roadKeyLimit,{},{},join?&editor_->map:nullptr,
                      suggesting?std::optional{edit.stroke.back()}:std::nullopt);
        if(!drag&&edit.history.empty())
            mapView_.drawStroke(dc,edit.stroke,edit.hover,join!=nullptr,join&&!join->road.tolerance,invalid,ready);
        if(drag)paintPointDrag(dc,edit);
        else if(ready){
            mapView_.drawEnds(dc,shown.map,*selection);
            mapView_.drawControls(dc,edit.points,edit.interior(*editor_,edit.hover)?edit.hover:std::nullopt,{});
        }else if(join)mapView_.drawJoins(dc,edit.joins,edit.active);
        const int row=top+side+14;
        const bool canChange=!empty&&!edit.dragging&&!drag;
        editButton(dc,EditAction::RemovePiece,{left,row,left+side/2-4,row+38},L"Step back",false,canChange);
        editButton(dc,EditAction::ClearRoad,{left+side/2+4,row,left+side,row+38},L"Clear line",false,canChange);

        text(dc,{split,top-32,right,top-6},ready?L"New route":join?L"Live preview":L"Current route",buttonFont_,ink);
        text(dc,{split+118,top-32,right,top-6},std::to_wstring(shown.values.layout.count())+L" pieces",
             smallFont_,muted,DT_RIGHT|DT_VCENTER|DT_SINGLELINE);
        const auto fit=scr::runtime::fitPresentationImage(320,185,right-split,client.bottom-420,false);
        const int x=split+fit.x,y=top+fit.height+22;
        drawPixels(dc,{x,top,x+fit.width,top+fit.height},shown.preview.pixels(),154);
        std::wstring title,hint,note=L"Draw in either direction. The start line and jump stay fixed.";
        if(drag){
            title=invalid?L"No fit here":drag->preview?L"Move to "+name(*edit.hover):L"Point at "+name(drag->start);
            hint=!edit.error.empty()?edit.error:drag->moves.empty()?
                L"No room to move this point. Try another square on the road or remove a nearby point.":
                invalid?L"Drag to a blue dot. Releasing here keeps the previous shape.":
                L"Drag to a blue dot and release. Both ends and the other white points stay fixed.";
            note=std::to_wstring(drag->moves.size())+(drag->moves.size()==1?L" available square":L" available squares");
        }else if(invalid){
            title=L"No join here";
            hint=edit.error;
        }else if(join){
            const auto tolerance=join->road.tolerance;
            const auto fitName=!tolerance?L"Exact match":tolerance==1?L"Rounded corners":L"Wider turns";
            if(ready){
                title=edit.history.empty()?fitName:L"Refine road";
                hint=edit.points.empty()?L"Click the gold road to add a control point, or drag it straight away. Both square ends stay fixed.":
                     L"Drag a white point to reshape the road. Click the gold road to add another. Right-click a point to remove it.";
                note=!edit.history.empty()?L"Step back undoes one change. New bends bank automatically.":
                     tolerance?L"Blue squares show your original line. Grey shows the old road.":
                     options_.trackDraft.empty()?L"New bends bank automatically. Apply the road to try it this session.":
                     L"New bends bank automatically. Apply the road, then Test Drive to save.";
            }else{
                title=(suggesting?L"Join at ":L"Release at ")+name(join->cell);
                hint=edit.connected()?L"Release to finish here, or keep drawing towards another green dot.":
                    edit.dragging?L"Gold follows your stroke. Green shows a possible finish. Drag to a green dot to join.":
                    L"Hover over a green dot to preview the join. Click to finish, or drag from the white square to continue.";
                note=std::to_wstring(edit.joins.size())+(edit.joins.size()==1?L" possible join":L" possible joins")+
                     L"   ·   "+fitName;
            }
        }else{
            title=empty?L"Start on the road":edit.dragging?L"Draw your route":L"Continue the line";
            hint=empty?L"Drag from a teal square through the grid. Green dots show where you can rejoin the road.":
                edit.dragging?L"Drag back over the line to erase. Release on a green dot to finish.":
                L"Drag from the white square to continue. Finish on a green dot.";
        }
        text(dc,{split,y,right,y+35},title,titleFont_,invalid?rgb(255,130,117):ready||drag?gold:join?rgb(145,245,149):ink);
        text(dc,{split,y+42,right,y+121},hint,bodyFont_,muted,DT_LEFT|DT_WORDBREAK);
        text(dc,{split,y+125,right,y+192},note,smallFont_,teal,DT_LEFT|DT_WORDBREAK);
        text(dc,{split,client.bottom-85,right,client.bottom-57},L"Backspace   Step back       C   Clear line",smallFont_,muted);
        text(dc,{split,client.bottom-56,right,client.bottom-23},L"Enter   Apply road       Esc   Cancel",bodyFont_,ink);
    }
    void paintReshape(HDC dc,RECT client,int top,int side,int split){
        const auto& edit=*reshape_;
        const auto& shown=edit.display(*editor_);
        const auto& span=edit.selection();
        const bool invalid=edit.drag?edit.drag->invalid:edit.invalid;
        const bool ready=edit.preview&&!invalid&&!edit.busy();
        const bool canSwitch=!edit.busy()&&!edit.preview&&edit.history.empty()&&!selecting_;
        const auto ink=rgb(237,234,226),muted=rgb(167,184,196),gold=rgb(255,186,96),blue=rgb(164,223,255);
        const int right=client.right-32,panel=client.bottom-224;
        text(dc,{30,7,client.right-275,40},edit.whole?L"Move stretch":L"Reshape road",titleFont_,ink);
        text(dc,{32,35,right-399,60},L"Little Ramp   ·   Edit Draft",smallFont_,muted);
        editButton(dc,EditAction::TestSection,{right-388,14,right-246,51},L"Test Section  (T)",false,canTestSection());
        editButton(dc,EditAction::Apply,{right-238,14,right-104,51},edit.whole?L"Apply move":L"Apply shape",ready,ready);
        editButton(dc,EditAction::Cancel,{right-96,14,right,51},L"Cancel");
        const auto location=[](const DraftView& view,const ElevationStretch& range){
            auto name=scr::replay::cellName(view.map.pieces[range.first()]);
            if(range.size()>1)name+=L" – "+scr::replay::cellName(view.map.pieces[range.last()]);
            return name;
        };
        const auto from=location(*editor_,stretch_);
        auto caption=from;
        if(edit.whole&&ready)caption+=L"   →   "+location(shown,edit.shown);
        else if(!edit.whole&&span.size()>=3){
            const auto count=edit.points.size()+(edit.drag&&!invalid&&!edit.hasPoint(edit.drag->start));
            if(count)caption+=L"   ·   "+std::to_wstring(count)+(count==1?L" point":L" points");
            if(edit.hover){
                const auto cell=*edit.hover;
                caption+=L"   ·   "+std::wstring(1,wchar_t(L'A'+cell.column))+std::to_wstring(cell.row+1);
            }
        }
        text(dc,{32,top-38,32+side,top-6},caption,buttonFont_,gold);
        mapView_.draw(dc,{32,top,32+side,top+side},shown.map,&span,edit.whole?span.tip():scr::replay::roadKeyLimit,{}, {},
                      &shown!=editor_.get()?&editor_->map:nullptr);
        if(edit.drag)paintPointDrag(dc,edit);
        else{
            mapView_.drawMoves(dc,shown.map,span,edit.moves,edit.grip,edit.delta,invalid,edit.whole);
            if(!edit.whole&&!selecting_){
                // The initial suggested grip is a plus, not a held point.
                if(!edit.moves.empty()&&!edit.hasPoint(edit.grip))mapView_.drawControls(dc,{},edit.grip,{});
                const auto hover=edit.interior(*editor_,edit.hover)?edit.hover:std::nullopt;
                mapView_.drawControls(dc,edit.points,hover,{});
            }
        }
        text(dc,{split,top-38,right,top-6},L"Track preview",buttonFont_,ink);
        text(dc,{split+115,top-38,right,top-6},std::to_wstring(shown.values.layout.count())+L" pieces",
             bodyFont_,muted,DT_RIGHT|DT_VCENTER|DT_SINGLELINE);
        const auto fit=scr::runtime::fitPresentationImage(320,185,right-split,side-72,false);
        const LONG x=split+fit.x;
        drawPixels(dc,{x,top,x+fit.width,top+fit.height},shown.preview.pixels(),154);
        text(dc,{split,top+side-62,right,top+side-33},edit.whole?L"Gold road   ·   Your selection":
             L"Gold squares   ·   Fixed ends",bodyFont_,gold);
        const bool showDots=edit.whole||edit.drag||!edit.moves.empty();
        text(dc,{split,top+side-32,right,top+side-4},
             showDots?L"Blue dots   ·   Available positions":L"White dots   ·   Control points",bodyFont_,showDots?blue:ink);
        fill(dc,{0,panel,client.right,client.bottom},rgb(23,29,36));
        std::wstring title,hint;
        if(selecting_||(!edit.whole&&span.size()<3)){
            title=L"Select a stretch";
            hint=L"Drag along the road to set both ends. Leave room for bends on either side of the point.";
        }else if(edit.drag&&edit.drag->moves.empty()){
            title=L"No room to move this point";
            hint=L"Try another square on the gold road or right-click a nearby point to release it.";
        }else if(invalid){
            title=L"The road cannot join here";
            hint=L"Drag to a blue dot. Releasing here keeps the previous shape.";
        }else if(edit.whole){
            title=edit.moves.empty()?L"Choose a different stretch":ready?L"Preview your move":L"Drag the gold road";
            hint=edit.moves.empty()?L"Try a shorter stretch. The jump stays in place.":
                L"Drag the selection to a blue dot. The surrounding road will move to reconnect.";
        }else if(edit.drag){
            title=L"Move point";
            hint=L"Drag to a blue dot and release. Both ends and the other white points stay fixed.";
        }else{
            title=edit.points.empty()?L"Add a control point":L"Refine the road";
            hint=L"Click the gold road to add a point. Drag a point to reshape the road. Right-click a point to remove it.";
        }
        text(dc,{32,panel+12,right,panel+54},title,titleFont_,invalid?rgb(255,120,111):ink);
        text(dc,{32,panel+57,right,panel+109},edit.error.empty()?hint:edit.error,bodyFont_,muted,DT_LEFT|DT_WORDBREAK);
        const auto note=edit.whole?L"The jump stays in place. Both ends reconnect automatically.":
            ready?L"Grey shows the old road. Apply shape keeps all your changes as one edit.":
            L"Only the road between the squares can change. New bends bank automatically.";
        text(dc,{32,panel+108,right,panel+143},note,smallFont_,muted);
        editButton(dc,EditAction::BuildRoad,{32,panel+157,212,panel+196},L"Lay pieces…  (B)",false,canSwitch);
        editButton(dc,EditAction::MoveStretch,{222,panel+157,388,panel+196},
                   edit.whole?L"Reshape road":L"Move stretch",false,canSwitch);
        if(!edit.whole)editButton(dc,EditAction::RemovePiece,{398,panel+157,561,panel+196},
                                  L"Step back  (Z)",false,!edit.busy()&&!edit.history.empty());
        if(edit.whole||right>=780)
            text(dc,{edit.whole?398:571,panel+157,right,panel+196},L"Enter   Apply       Esc   Cancel",bodyFont_,muted,
                 DT_RIGHT|DT_SINGLELINE|DT_VCENTER);
    }
    void paintRoad(HDC dc,RECT client,int top,int side,int split){
        const auto& edit=*roadEdit_;
        const auto& shown=edit.preview?*edit.preview:*editor_;
        const auto& placed=edit.placed;
        const bool lower=edit.run==RoadRun::ToJump,joined=edit.path.joined();
        const auto ink=rgb(237,234,226),muted=rgb(167,184,196),gold=rgb(255,186,96),teal=rgb(99,207,192);
        const int right=client.right-32,panel=client.bottom-224;
        text(dc,{30,6,350,39},L"Build road",titleFont_,ink);
        text(dc,{32,37,right-260,59},L"Little Ramp  ·  Follow the direction of the lap",smallFont_,muted);
        editButton(dc,EditAction::Apply,{right-238,14,right-104,51},L"Apply road",true,bool(edit.preview));
        editButton(dc,EditAction::Cancel,{right-96,14,right,51},L"Cancel");
        const int mid=32+side/2;
        editButton(dc,EditAction::ToJump,{32,top-39,mid-4,top-6},L"To jump",lower);
        editButton(dc,EditAction::ToGrid,{mid+4,top-39,32+side,top-6},L"To grid",!lower);
        mapView_.drawRoad(dc,{32,top,32+side,top+side},shown.map,edit.run,placed,edit.path);
        text(dc,{split,top-38,right,top-6},joined?L"Track preview":L"Open road",buttonFont_,ink);
        if(joined){
            text(dc,{split+120,top-38,right,top-6},std::to_wstring(shown.values.layout.count())+L" pieces",bodyFont_,muted,
                 DT_RIGHT|DT_SINGLELINE|DT_VCENTER);
            const auto fit=scr::runtime::fitPresentationImage(320,185,right-split,side-72,false);
            const LONG x=split+fit.x;
            drawPixels(dc,{x,top,x+fit.width,top+fit.height},shown.preview.pixels(),154);
        }else{
            text(dc,{split,top+20,right,top+56},L"No suggested join from here",buttonFont_,gold);
            text(dc,{split,top+56,right,top+85},L"Remove a piece or try another turn.",bodyFont_,ink);
        }
        const int bottom=top+side;
        text(dc,{split,bottom-61,right,bottom-34},L"Gold   ·   Click to cut from that piece",bodyFont_,gold);
        text(dc,{split,bottom-32,right,bottom-5},L"Teal   ·   Click to accept up to that piece",bodyFont_,teal);
        fill(dc,{0,panel,client.right,client.bottom},rgb(23,29,36));
        const auto cellName=[](scr::replay::GridCell c){
            return std::wstring(1,wchar_t(L'A'+c.column))+std::to_wstring(c.row+1);
        };
        constexpr const wchar_t* directions[]={L"north",L"north-east",L"east",L"south-east",L"south",L"south-west",L"west",L"north-west"};
        const auto info=placed.joined()?L"Road joined at "+cellName(placed.target):
            L"Next  "+cellName(placed.cursor)+L"  ·  "+directions[placed.heading]+L"     Join at  "+cellName(placed.target);
        text(dc,{32,panel+6,right,panel+43},info,buttonFont_,ink);
        const bool open=!placed.joined(),diagonal=placed.heading%2;
        const auto slot=[&](int n,int cols,int y){
            const int w=right-32+8;
            return RECT{32+n*w/cols,panel+y,24+(n+1)*w/cols,panel+y+39};
        };
        editButton(dc,EditAction::Left90,slot(0,5,48),L"Left 90°",false,open&&!diagonal);
        editButton(dc,EditAction::Left45,slot(1,5,48),L"Left 45°",false,open);
        editButton(dc,EditAction::Straight,slot(2,5,48),diagonal?L"Diagonal":L"Straight",false,open);
        editButton(dc,EditAction::Right45,slot(3,5,48),L"Right 45°",false,open);
        editButton(dc,EditAction::Right90,slot(4,5,48),L"Right 90°",false,open&&!diagonal);
        editButton(dc,EditAction::RemovePiece,slot(0,3,97),L"Remove last",false,!edit.prefix.empty());
        editButton(dc,EditAction::ClearRoad,slot(1,3,97),L"Clear stretch",false,!edit.prefix.empty());
        editButton(dc,EditAction::JoinRoad,slot(2,3,97),L"Join road",false,open&&joined);
        const auto hint=!edit.error.empty()?edit.error:!open&&!edit.preview?
            L"Click a gold piece to start replacing road, or clear this stretch.":
            L"Apply replaces this stretch and grades it between the ends. Undo restores the previous road.";
        text(dc,{32,panel+145,right,panel+177},hint,bodyFont_,edit.error.empty()?ink:gold,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);
        text(dc,{32,panel+178,right,panel+210},L"↑  ahead     ← →  45°     Shift + ← →  90°     Backspace  remove     J  join     Enter  apply     Esc  cancel",smallFont_,muted);
    }
    void paintGradient(HDC dc,RECT client,int split,int quick){
        const auto& edit=*gradient_;
        const auto& map=editor_->map;
        const auto ink=rgb(237,234,226),muted=rgb(167,184,196),teal=rgb(99,207,192),gold=rgb(255,186,96);
        const int right=client.right-32,top=client.bottom-224,mid=(right+split)/2;
        const bool constant=edit.mode==Gradient::Constant;
        const auto centred=DT_CENTER|DT_SINGLELINE|DT_VCENTER;
        text(dc,{30,7,300,40},L"Apply Gradient",titleFont_,ink);
        auto range=scr::replay::cellName(map.pieces[stretch_.first()]);
        if(stretch_.size()>1)range+=L" to "+scr::replay::cellName(map.pieces[stretch_.last()]);
        text(dc,{31,36,right-260,58},L"Little Ramp  ·  "+range,bodyFont_,muted);
        editButton(dc,EditAction::Cancel,{right-252,14,right-158,50},L"Cancel");
        editButton(dc,EditAction::Apply,{right-148,14,right,50},L"Apply Gradient",edit.error.empty(),edit.error.empty());
        text(dc,{split,quick-32,right,quick-5},constant?L"Even slope across the whole stretch":L"Ease in and out at both ends",bodyFont_,teal);
        editButton(dc,EditAction::Constant,{split,quick,mid-4,quick+40},L"Constant  (C)",constant);
        editButton(dc,EditAction::Eased,{mid+4,quick,right,quick+40},right-split>=360?L"Smooth transition  (S)":L"Smooth transition",!constant);

        fill(dc,{0,top,client.right,client.bottom},rgb(23,29,36));
        const auto [segment,point]=edit.ends[edit.active];
        scr::replay::drawElevation(dc,{32,top+51,right,top+147},map,stretch_,editor_->values,segment,point,smallFont_);
        text(dc,{220,top+2,right-188,top+27},edit.reversed?L"←  Driving direction":L"Driving direction  →",smallFont_,muted,centred);
        for(unsigned i=0;i<2;++i){
            const auto [s,p]=edit.ends[i];
            const auto& piece=map.pieces[s];
            const int x=edit.fieldLeft(client,i),y=top+155;
            const auto label=std::wstring(i?L"End":L"Start")+L"  ·  "+scr::replay::cellName(piece)+L"  ·  "+scr::replay::heightLabel(piece.profile[p]);
            text(dc,{x,top+2,x+188,top+27},label,buttonFont_,i==edit.active?gold:teal,centred);
            editButton(dc,i?EditAction::EndDown:EditAction::StartDown,{x,y,x+34,y+38},L"−");
            editButton(dc,i?EditAction::EndUp:EditAction::StartUp,{x+154,y,x+188,y+38},L"+");
            fill(dc,{x+38,y,x+150,y+38},i==edit.active?gold:rgb(64,80,92));
            fill(dc,{x+39,y+1,x+149,y+37},rgb(16,23,30));
        }
        const auto keys=drivePad_.pad.connected?L"← →  end    ↑ ↓  height    X  slope":L"Tab  switch ends    ↑ ↓  height";
        text(dc,{220,top+155,right-188,top+174},keys,smallFont_,muted,centred);
        text(dc,{220,top+174,right-188,top+193},drivePad_.pad.connected?L"A  apply    B  cancel":L"Enter  apply    Esc  cancel",smallFont_,ink,centred);
        const auto note=edit.limited?L"Bank limits have adjusted part of this gradient.":
            L"Replaces interior pins and joins. Adjoining pieces share the end heights.";
        text(dc,{32,top+196,right,client.bottom-3},edit.error.empty()?note:edit.error,smallFont_,
             edit.error.empty()&&!edit.limited?muted:gold,centred);
    }
    void paintEditor(HDC dc,RECT client){
        const auto ink=rgb(237,234,226),muted=rgb(167,184,196);
        const bool hill=elevationSegment(selectedSegment_);
        editButtons_.fill({});
        if(drawing_){paintDrawing(dc,client);return;}

        const int panelTop=client.bottom-224;
        const int width=std::max(1L,client.right-88);
        const int cell=std::max(1,std::min((width*46/100)/16,(panelTop-124)/16));
        const int side=16*cell;
        const int top=104+std::max(0,(panelTop-122-side)/2);
        const int split=32+side+24;
        if(reshape_){paintReshape(dc,client,top,side,split);return;}
        if(roadEdit_){paintRoad(dc,client,top,side,split);return;}
        const int right=client.right-32;
        const auto& map=editor_->map;
        const auto& piece=map.pieces.at(selectedSegment_);
        const bool editable=editableSegment(selectedSegment_);
        const auto& draft=editor_->values;
        const auto height=editable?draft.height(selectedSegment_,selectedPoint_):0;
        const auto [low,high]=hill?draft.centreLimits(selectedSegment_,selectedPoint_):
                                   std::pair<int,int>{0,scr::replay::maximumRampSteps};
        // Keep a location visible between gestures, including keyboard and pad edits.
        auto marker=hoveredPoint_;
        if(hill&&(!marker||dragStart_))marker=LittleRampDraft::Point{selectedSegment_,selectedPoint_};
        if(gradient_)marker=gradient_->ends[gradient_->active];
        if(!marker&&selectedSegment_==takeoffSegment)marker=LittleRampDraft::Point{takeoffSegment,unsigned(piece.profile.size()-1)};
        if(!marker&&selectedSegment_==landingSegment)marker=LittleRampDraft::Point{landingSegment,1};
        const auto hovered=hoveredSegment_.value_or(marker?marker->first:selectedSegment_);
        const int captionLeft=gradient_?114:212;
        if(gradient_)text(dc,{32,top-34,180,top-6},L"Track map",buttonFont_,ink);
        else{
            std::wstring move=draft.layout.moved()?L"Restore layout":L"Move straight ↑";
            move+=drivePad_.pad.connected?L"  (LS)":L"  (M)";
            editButton(dc,EditAction::MoveStraight,{32,top-40,204,top-5},move,draft.layout.moved());
        }
        const auto& shown=cornerPreview_?*cornerPreview_:*editor_;
        const auto corner=draggingCorner_?draggingCorner_:hoveredCorner_;
        const auto layout=shown.values.layout;
        std::wstring caption;
        if(corner){
            const auto handle=layout.handle(*corner);
            caption=std::wstring(1,wchar_t(L'A'+handle.column))+std::to_wstring(handle.row+1);
            if(side>=320)caption+=L"  ·  "+std::to_wstring(layout.count())+L" pieces";
        }else caption=scr::replay::cellName(map.pieces[hovered])+L"  ·  "+scr::replay::pieceName(map,hovered);
        text(dc,{captionLeft,top-34,32+side,top-6},caption,smallFont_,muted,DT_RIGHT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS);
        const bool multiple=stretch_.size()>1;
        const bool showHandles=!gradient_&&!corner&&!dragStart_&&!hoveredPoint_&&stretch_.size()>=3;
        if(showHandles){
            const auto point=controlPoint();
            marker=LittleRampDraft::Point{point,scr::replay::centrePoint(point)};
        }
        if(draggingCorner_)marker.reset();
        mapView_.draw(dc,{32,top,32+side,top+side},shown.map,&stretch_,gradient_?marker->first:selectedSegment_,hoveredSegment_,marker);
        if(showHandles)mapView_.drawEnds(dc,map,stretch_);
        if(!gradient_)mapView_.drawCorners(dc,layout,corner);

        text(dc,{split,top-34,right,top-6},L"Track preview",buttonFont_,ink);
        if(!gradient_&&!hill&&!layout.road)text(dc,{split+120,top-34,right,top-6},L"Drag gold corners",
                           smallFont_,rgb(255,186,96),DT_RIGHT|DT_VCENTER|DT_SINGLELINE);
        // Crop the original preview's menu instructions below the chequered frame.
        const auto fit=scr::runtime::fitPresentationImage(320,185,right-split,side-82,false);
        const LONG previewLeft=split+fit.x;
        drawPixels(dc,{previewLeft,top,previewLeft+fit.width,top+fit.height},shown.preview.pixels(),154);
        const int quick=top+side-40;
        if(gradient_){paintGradient(dc,client,split,quick);return;}
        text(dc,{30,7,300,40},L"Little Ramp",titleFont_,ink);
        const std::wstring name=options_.trackDraft.empty()?L"Session draft":options_.trackDraft.filename().wstring();
        text(dc,{31,36,client.right-(hill?528:355),58},L"Edit Draft  ·  "+name,bodyFont_,muted,DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
        const auto button=[&](EditAction action,RECT rect,const std::wstring& label,bool selected=false,bool enabled=true){
            editButton(dc,action,rect,label,selected,enabled);
        };
        button(EditAction::Undo,{right-300,15,right-218,49},L"Undo",false,!undo_.empty());
        button(EditAction::Redo,{right-210,15,right-128,49},L"Redo",false,!redo_.empty());
        button(EditAction::Reset,{right-120,15,right,49},multiple?L"Reset stretch":L"Reset piece",false,stretch_.modified(draft));
        if(hill){
            const bool pinned=selectedPoint_&&selectedPoint_<scr::replay::lastPoint(selectedSegment_)&&draft.pinned(selectedSegment_,selectedPoint_);
            button(EditAction::Release,{right-484,15,right-410,49},L"Unpin",false,pinned);
            button(EditAction::UnpinAll,{right-402,15,right-308,49},L"Unpin all",false,stretch_.hasPins(draft));
        }
        const auto shortcut=[&](EditAction action,unsigned segment,RECT rect,int steps){
            const auto label=scr::replay::pieceName(map,segment)+(rect.right-rect.left<96?L" ":L"   ")+std::to_wstring(steps);
            button(action,rect,label,selectedSegment_==segment);
            fill(dc,{rect.left,rect.top,rect.left+4,rect.bottom},
                 selectedSegment_==segment?rgb(255,186,96):rgb(99,207,192));
        };
        std::wstring tip;
        if(cornerPreview_)tip=L"Release to place the bend  ·  Esc to cancel";
        else if(corner)tip=L"Drag to a gold outline to move the bend";
        else if(blockedExtension_)tip=L"Choose adjoining teal road pieces";
        else if(hoveredTool_==EditAction::TestSection)tip=L"Rolling start before the selection  ·  No save";
        else if(hoveredTool_==EditAction::Reshape)tip=L"V  ·  Reshape between two fixed ends";
        else if(hoveredTool_==EditAction::MoveStraight)tip=draft.layout.moved()?
            L"Restore the original road and its omitted pieces":L"Move the bottom straight to row 15";
        else if(hoveredPoint_)tip=L"White dot on map  ·  "+scr::replay::cellName(map.pieces[hovered])+L"  ·  Piece "+std::to_wstring(map.layout.number(hovered));
        else if(hoveredSegment_&&interior(*hoveredSegment_))tip=L"Drag a point  ·  Both ends stay fixed";
        else if(!hill)tip=L"Drag across teal road to select a stretch";
        else if(hoveredTool_==EditAction::Smooth)tip=stretch_.hasPins(draft)?
            L"S  ·  Curve through pins and both ends":L"S  ·  Round the road through its joins";
        else if(hoveredTool_==EditAction::Flatten)tip=L"F  ·  Clear pins and grade between both ends";
        else if(hoveredTool_==EditAction::GradientTool)tip=L"G  ·  Set both heights and choose a slope";
        else if(showHandles)tip=L"Pull the white point between the gold squares";
        else{
            tip=multiple?L"Shift-drag to shape":L"Shift-click to extend";
            tip+=piece.banked?L"  ·  Centre height "+std::to_wstring(low)+L"–"+std::to_wstring(high):
                              L"  ·  Pull above the graph";
        }
        text(dc,{split,quick-32,right,quick-5},tip,bodyFont_,blockedExtension_?rgb(255,186,96):rgb(99,207,192));
        const int columns=hill?4:2;
        const auto slot=[&](int i){
            const int span=right-split+8;
            return RECT{split+span*i/columns,quick,split+span*(i+1)/columns-8,quick+40};
        };
        if(hill){
            const bool showKeys=right-split>=400;
            button(EditAction::Smooth,slot(0),showKeys?L"Smooth  (S)":L"Smooth",hoveredTool_==EditAction::Smooth);
            button(EditAction::Flatten,slot(1),showKeys?L"Flatten  (F)":L"Flatten",hoveredTool_==EditAction::Flatten);
            button(EditAction::GradientTool,{slot(2).left,quick,right,quick+40},showKeys?L"Apply Gradient  (G)":L"Apply Gradient",true);
            const int rampWidth=std::min(110,(right-split-116)/2);
            shortcut(EditAction::Takeoff,takeoffSegment,{right-2*rampWidth-8,top-36,right-rampWidth-8,top-5},draft.takeoff);
            shortcut(EditAction::Landing,landingSegment,{right-rampWidth,top-36,right,top-5},draft.landing);
        }else{
            shortcut(EditAction::Takeoff,takeoffSegment,slot(0),draft.takeoff);
            shortcut(EditAction::Landing,landingSegment,slot(1),draft.landing);
        }

        fill(dc,{0,panelTop,client.right,client.bottom},rgb(23,29,36));
        fill(dc,{0,panelTop,client.right,panelTop+1},rgb(55,65,76));
        const int row=panelTop+48;
        const int actions=panelTop+(multiple?156:139);
        if(!multiple){
            const auto position=L"Piece "+std::to_wstring(map.layout.number(selectedSegment_))+(map.layout.moved()?L"":L" of 44")+
                                L"   ·   "+scr::replay::cellName(piece);
            text(dc,{32,panelTop+10,230,row-2},position,bodyFont_,muted);
            button(EditAction::Previous,{32,row,64,row+38},L"‹");
            text(dc,{64,row,204,row+38},scr::replay::pieceName(map,selectedSegment_),buttonFont_,ink,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
            button(EditAction::Next,{204,row,236,row+38},L"›");
            text(dc,{260,panelTop+10,393,row-2},hill?L"Point height":L"Height steps",bodyFont_,muted);
        }
        if(editable){
            const int x=multiple?right-153:hill?242:260,y=multiple?actions:row;
            const auto displayed=hill?piece.profile.at(selectedPoint_):height;
            const auto label=scr::replay::heightLabel(displayed);
            const int plus=x+(hill?117:83);
            button(EditAction::Lower,{x,y,x+36,y+38},L"−",false,displayed>low);
            text(dc,{x+37,y,plus-1,y+38},label,label.size()>7?smallFont_:label.size()>5?buttonFont_:titleFont_,ink,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
            button(EditAction::Raise,{plus,y,plus+36,y+38},L"+",false,displayed<high);
        }else{
            text(dc,{260,row,379,row+38},L"Read-only",bodyFont_,muted);
        }
        const RECT profile{multiple?32:403,panelTop+(multiple?51:34),right,panelTop+(multiple?147:130)};
        hillGraph_=profile;
        paintElevationHeading(dc,{profile.left,panelTop+3,right,panelTop+(multiple?26:32)},hill?rgb(99,207,192):ink,muted);
        scr::replay::drawElevation(dc,profile,map,stretch_,draft,selectedSegment_,selectedPoint_,smallFont_);
        if(hill){
            const auto last=scr::replay::lastPoint(selectedSegment_);
            const bool join=selectedPoint_==0||selectedPoint_==last;
            const auto state=join?L"Shared":draft.pinned(selectedSegment_,selectedPoint_)?L"Pinned":L"Automatic";
            if(multiple){
                const auto before=selectedPoint_==0?map.layout.previous(selectedSegment_):selectedSegment_;
                auto label=join?L"Join "+std::to_wstring(map.layout.number(before))+L" / "+std::to_wstring(map.layout.number(map.layout.next(before))):
                    L"#"+std::to_wstring(map.layout.number(selectedSegment_))+L"  ·  Point "+std::to_wstring(selectedPoint_+1);
                if(right>=1120)label+=L"   ·   "+std::wstring(state)+L"   ·   Height";
                if(right>=980)text(dc,{718,actions,right-160,actions+38},label,smallFont_,ink,DT_RIGHT|DT_SINGLELINE|DT_VCENTER);
            }else{
                const auto pointLabel=selectedPoint_==0?L"Entry from "+scr::replay::cellName(map.pieces[map.layout.previous(selectedSegment_)]):
                    selectedPoint_==last?L"Exit to "+scr::replay::cellName(map.pieces[map.layout.next(selectedSegment_)]):
                    L"Point "+std::to_wstring(selectedPoint_+1)+L" of "+std::to_wstring(last+1);
                text(dc,{32,row+43,230,row+81},pointLabel,bodyFont_,rgb(99,207,192));
                text(dc,{260,row+43,379,row+81},state,bodyFont_,muted,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
            }
        }
        if(piece.profile.empty())text(dc,profile,L"Gap",bodyFont_,muted,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
        const bool narrow=right-(multiple?162:0)<714;
        const auto actionSlot=[&](int left,int end){
            const auto x=[&](int n){return narrow?32+(n-32)*(right-32-(multiple?162:0))/682:n;};
            return RECT{x(left),actions,x(end),actions+36};
        };
        button(EditAction::TestDrive,actionSlot(32,138),narrow?L"Drive":L"Test Drive",true);
        button(EditAction::TestJump,actionSlot(146,250),narrow?L"Jump":L"Test Jump",true);
        button(EditAction::TestSection,actionSlot(258,398),narrow?L"Section":L"Test Section (T)",true,canTestSection());
        button(EditAction::Reshape,actionSlot(406,524),narrow?L"Reshape":L"Reshape road");
        button(EditAction::Draw,actionSlot(532,636),narrow?L"Draw":L"Draw road");
        button(EditAction::Back,actionSlot(644,714),L"Back");
        const bool originalRunUp=draft.layout.road||!(draft.forJumpTest()==draft);
        const auto save=options_.trackDraft.empty()?L"Session only.":L"Drive and Jump save. Section is temporary.";
        const bool compact=client.right<900;
        if(multiple){
            const auto controls=drivePad_.pad.connected?L"Y + LB / RB  range     ↑ ↓  point":
                compact?L"[ ]  point     U  unpin all":L"[ ]  point     Ctrl + ← / →  fine height     U  unpin all";
            const std::wstring note=draft.layout.road?L"     Test Jump uses the base layout.":originalRunUp?L"     Test Jump uses the original run-up.":L"";
            text(dc,{32,actions+39,right,client.bottom-3},std::wstring(controls)+L"     "+save+note,smallFont_,muted);
        }else{
            if(right>=900)text(dc,{728,actions,right,actions+(originalRunUp?18:36)},right<980?L"Section is temporary.":save,smallFont_,muted);
            if(originalRunUp&&right>=960)text(dc,{728,actions+18,right,actions+36},draft.layout.road?L"Test Jump uses the base layout.":L"Test Jump uses the original run-up.",smallFont_,muted);
            std::wstring hints;
            if(drivePad_.pad.connected){
                hints=hill?L"LB / RB  piece     ↑ ↓  point":L"LB / RB  piece     ↑ ↓  ramps";
                hints+=L"     ← →  height     A  drive     X  jump     Start  section     B  back";
            }else{
                hints=hill?L"PgUp / PgDn  piece     [ ]  point":L"PgUp / PgDn  piece     ↑ ↓  ramps";
                hints+=L"     ← →  height";
                if(hill)hints+=L"     Ctrl + ← / →  fine height     U  unpin all";
                if(!hill||!compact)hints+=L"     ENTER  drive     J  jump     T  section     ESC  back";
            }
            text(dc,{32,client.bottom-33,right,client.bottom-8},hints,smallFont_,muted);
        }
    }
    void seek(int x){const double t=std::clamp(double(x-timeline_.left)/std::max(1L,timeline_.right-timeline_.left),0.0,1.0);position_=t*double(scene_->frames().size()-1);}
    void toggle(){
        if(live_){if(scene_->liveTerminal())return;driveLatch_.clear();keys_.fill(false);}
        else if(position_>=scene_->frames().size()-1)position_=0;
        paused_=!paused_;if(!paused_){last_=std::chrono::steady_clock::now();timing_.interrupt();}
        if(audio_)audio_->setPlaying(!paused_);
    }
    LRESULT message(HWND window,UINT message,WPARAM w,LPARAM l){
        switch(message){
        case WM_ERASEBKGND:return 1;
        case WM_GETMINMAXINFO:{auto* p=reinterpret_cast<MINMAXINFO*>(l);p->ptMinTrackSize={690,650};return 0;}
        case WM_SIZE:
            if(w==SIZE_MINIMIZED)timing_.interrupt();
            if(gradient_)gradient_->layout(window);
            hoveredPoint_.reset();InvalidateRect(window,nullptr,FALSE);return 0;
        case WM_CTLCOLOREDIT:{
            const auto dc=reinterpret_cast<HDC>(w);
            SetTextColor(dc,rgb(237,234,226));
            SetBkColor(dc,rgb(16,23,30));
            SetDCBrushColor(dc,rgb(16,23,30));
            return LRESULT(GetStockObject(DC_BRUSH));}
        case WM_COMMAND:
            if(gradient_){
                if(HIWORD(w)==EN_CHANGE)previewGradient(window);
                if(HIWORD(w)==EN_SETFOCUS){
                    gradient_->active=reinterpret_cast<HWND>(l)==gradient_->fields[1]?1:0;
                    InvalidateRect(window,nullptr,FALSE);
                }
            }
            return 0;
        case WM_ACTIVATEAPP:if(live_&&!w){paused_=true;keys_.fill(false);driveLatch_.clear();audio_->setPlaying(false);InvalidateRect(window,nullptr,FALSE);}return 0;
        case WM_KEYUP:if(live_&&w<keys_.size()){keys_[w]=false;if(!paused_)driveLatch_.sample(driveMask());}return 0;
        case WM_KEYDOWN:
            if(draggingCorner_){if(w==VK_ESCAPE)finishCornerDrag(window);return 0;}
            if(editor_&&w=='T'&&!(l&0x40000000)&&canTestSection()){
                editAction(window,EditAction::TestSection);
                return 0;
            }
            if(drawing_){
                if(w==VK_ESCAPE)drawAction(window,EditAction::Cancel);
                else if(w==VK_BACK||w=='Z')drawAction(window,EditAction::RemovePiece);
                else if(w=='C')drawAction(window,EditAction::ClearRoad);
                else if(w==VK_RETURN&&!(l&0x40000000))drawAction(window,EditAction::Apply);
                return 0;
            }
            if(reshape_){
                if(w==VK_ESCAPE)finishReshape(window,false);
                else if(!reshape_->busy()&&!selecting_&&!(l&0x40000000)){
                    if(w==VK_RETURN)finishReshape(window,true);
                    else if(w==VK_BACK||w=='Z')editAction(window,EditAction::RemovePiece);
                    else if(w=='B')editAction(window,EditAction::BuildRoad);
                }
                return 0;
            }
            if(roadEdit_){if(!(l&0x40000000))roadKey(window,w);return 0;}
            if(gradient_){gradientKey(window,w,l);return 0;}
            if(editor_){
                // One adjustment per press, including at both height limits.
                if(l&0x40000000)return 0;
                switch(w){
                case VK_PRIOR:editAction(window,EditAction::Previous,GetKeyState(VK_SHIFT)<0);break;
                case VK_NEXT:editAction(window,EditAction::Next,GetKeyState(VK_SHIFT)<0);break;
                case VK_OEM_4:editAction(window,EditAction::PreviousPoint);break;
                case VK_OEM_6:editAction(window,EditAction::NextPoint);break;
                case VK_DELETE:editAction(window,EditAction::Release);break;
                case 'U':editAction(window,EditAction::UnpinAll);break;
                case 'S':editAction(window,EditAction::Smooth);break;
                case 'F':editAction(window,EditAction::Flatten);break;
                case 'D':editAction(window,EditAction::Draw);break;
                case 'V':editAction(window,EditAction::Reshape);break;
                case 'B':editAction(window,EditAction::BuildRoad);break;
                case 'G':editAction(window,EditAction::GradientTool);break;
                case 'M':editAction(window,EditAction::MoveStraight);break;
                case VK_UP:editAction(window,EditAction::Takeoff);break;
                case VK_DOWN:editAction(window,EditAction::Landing);break;
                case VK_LEFT:editAction(window,EditAction::Lower);break;
                case VK_RIGHT:editAction(window,EditAction::Raise);break;
                case 'Z':editAction(window,EditAction::Undo);break;
                case 'Y':editAction(window,EditAction::Redo);break;
                case 'R':editAction(window,EditAction::Reset);break;
                case VK_RETURN:editAction(window,EditAction::TestDrive);break;
                case 'J':editAction(window,EditAction::TestJump);break;
                case VK_ESCAPE:editAction(window,EditAction::Back);break;
                }
                return 0;
            }
            if(live_){
                if(w<keys_.size()&&(l&0x40000000)&&!keys_[w])return 0;
                if(w<keys_.size())keys_[w]=true;
                if(!(l&0x40000000)){
                    if(canEditDraft(options_)&&(w=='E'||(w==VK_ESCAPE&&(section_||driveMode_!=DriveMode::Practice))))editDraft(window);
                    else if(w=='P'||w==VK_ESCAPE)toggle();else if(w=='R')resetLive(window);else if(w=='I')interpolate_=!interpolate_;else if(w==VK_F2)wireframe_=!wireframe_;
                    else if(w=='M'){muted_=!muted_;audio_->setMuted(muted_);}
                }
                // Latch short taps immediately. Held keys must never insert
                // duplicate paints between the timer's scheduled frames.
                if(!paused_)driveLatch_.sample(driveMask());
                else if(!(l&0x40000000))InvalidateRect(window,nullptr,FALSE);
                return 0;
            }
            if(w==VK_SPACE)toggle();else if(w==VK_RIGHT){paused_=true;position_=std::min(double(scene_->frames().size()-1),std::floor(position_)+1);}
            else if(w==VK_LEFT){paused_=true;position_=std::max(0.0,std::floor(position_)-1);}else if(w==VK_HOME)position_=0;
            else if(w==VK_END){paused_=true;position_=double(scene_->frames().size()-1);}else if(w=='W')wireframe_=!wireframe_;
            else if(w=='I')interpolate_=!interpolate_;
            if(paused_)InvalidateRect(window,nullptr,FALSE);
            return 0;
        case WM_RBUTTONDOWN:{
            if(drawing_){removePoint(window,*drawing_,{short(LOWORD(l)),short(HIWORD(l))});return 0;}
            if(reshape_){
                if(reshape_->whole)finishReshape(window,false);
                else removePoint(window,*reshape_,{short(LOWORD(l)),short(HIWORD(l))});
                return 0;
            }
            if(roadEdit_){roadAction(window,EditAction::RemovePiece);return 0;}
            if(draggingCorner_){finishCornerDrag(window);return 0;}
            const POINT p{int(short(LOWORD(l))),int(short(HIWORD(l)))};
            if(editor_&&!gradient_&&!dragStart_&&!selecting_&&elevationSegment(selectedSegment_)){
                if(const auto point=graphPoint(p)){
                    selectPoint(*point);
                    editAction(window,EditAction::Release);
                }
            }
            return 0;}
        case WM_LBUTTONDOWN:{const POINT p{int(short(LOWORD(l))),int(short(HIWORD(l)))};
            if(editor_){
                if(dragStart_||selecting_||draggingCorner_)return 0;
                for(unsigned n=0;n<editButtons_.size();++n)if(PtInRect(&editButtons_[n],p)){
                    editAction(window,static_cast<EditAction>(n));return 0;
                }
                if(drawing_){beginStroke(window,p);return 0;}
                if(reshape_){reshapeClick(window,p,(w&MK_SHIFT)!=0);return 0;}
                if(roadEdit_){roadClick(window,p);return 0;}
                if(gradient_)return 0;
                if(const auto corner=mapView_.cornerAt(editor_->values.layout,p)){
                    draggingCorner_=corner;
                    hoveredSegment_.reset();hoveredPoint_.reset();hoveredTool_.reset();
                    SetCapture(window);
                    InvalidateRect(window,nullptr,FALSE);
                    return 0;
                }
                if(const auto point=graphPoint(p);point&&elevationSegment(selectedSegment_)){
                    selectPoint(*point);
                    dragStart_=editor_->values;
                    shapeStretch_=stretch_.size()>1&&(w&MK_SHIFT);
                    SetCapture(window);
                    const auto current=editor_->map.pieces[selectedSegment_].profile.at(selectedPoint_);
                    // Freeze the input scale for the gesture while the preview fits
                    // the growing hill. Grabbing a handle must not round its height.
                    dragScale_=scr::replay::elevationScale(editor_->map,stretch_);
                    dragCorrection_=0;
                    if(std::abs(dragScale_.yAt(hillGraph_,current)-p.y)>5)dragHill(window,p.y);
                    else{
                        dragCorrection_=current-dragScale_.heightAt(hillGraph_,p.y);
                        InvalidateRect(window,nullptr,FALSE);
                    }
                    return 0;
                }
                if(const auto segment=mapView_.hit(editor_->map,p)){
                    if(!(w&MK_SHIFT)&&interior(*segment))
                        pendingMove_=*segment;
                    else selectPiece(*segment,(w&MK_SHIFT)!=0);
                    if(elevationSegment(selectedSegment_)&&!blockedExtension_){
                        selecting_=true;
                        SetCapture(window);
                    }
                    InvalidateRect(window,nullptr,FALSE);
                    return 0;
                }
                return 0;
            }
            if(live_){
                if(canEditDraft(options_)&&PtInRect(&buttons_[3],p)){editDraft(window);return 0;}
                for(unsigned n=0;n<3;++n)if(PtInRect(&buttons_[n],p)){if(!n)toggle();else if(n==1)resetLive(window);else interpolate_=!interpolate_;}
                if(paused_)InvalidateRect(window,nullptr,FALSE);
                return 0;
            }
            if(PtInRect(&timeline_,p)){timing_.interrupt();dragging_=true;SetCapture(window);seek(p.x);}
            else for(unsigned n=0;n<buttons_.size();++n)if(PtInRect(&buttons_[n],p)){
                if(n==0)toggle();else if(n==1){position_=0;paused_=false;timing_={};}else if(n==2){paused_=true;position_=std::min(double(scene_->frames().size()-1),std::floor(position_)+1);}else speedIndex_=(speedIndex_+1)%4;
            }InvalidateRect(window,nullptr,FALSE);return 0;}
        case WM_MOUSEMOVE:
            if(editor_){
                const POINT mouse{int(short(LOWORD(l))),int(short(HIWORD(l)))};
                if(drawing_){traceStroke(window,mouse,false);return 0;}
                if(reshape_&&!selecting_){
                    if(reshape_->busy())dragRoad(window,mouse,false);
                    else{
                        const auto cell=mapView_.cellAt(mouse);
                        if(!reshape_->whole&&!(cell==reshape_->hover)){
                            if(cell&&!reshape_->hover){
                                TRACKMOUSEEVENT track{sizeof(track),TME_LEAVE,window,0};
                                TrackMouseEvent(&track);
                            }
                            reshape_->hover=cell;
                            InvalidateRect(window,nullptr,FALSE);
                        }
                        if(cell)SetCursor(LoadCursorW(nullptr,reshape_->whole||reshape_->interior(*editor_,cell)?IDC_SIZEALL:IDC_HAND));
                        else for(const auto& rect:editButtons_)if(PtInRect(&rect,mouse))SetCursor(LoadCursorW(nullptr,IDC_HAND));
                    }
                    return 0;
                }
                if(gradient_||roadEdit_){
                    if(roadEdit_&&mapView_.cellAt(mouse))SetCursor(LoadCursorW(nullptr,IDC_HAND));
                    for(const auto& rect:editButtons_)if(PtInRect(&rect,mouse))SetCursor(LoadCursorW(nullptr,IDC_HAND));
                    return 0;
                }
                if(draggingCorner_){dragCorner(window,mouse);return 0;}
                if(selecting_){
                    if(startDirectMove(window,mouse)){dragRoad(window,mouse,false);return 0;}
                    if(const auto part=mapView_.hit(editor_->map,mouse)){
                        if(pendingMove_){
                            if(stretch_.contains(*part))return 0;
                            selectPiece(*pendingMove_);
                            pendingMove_.reset();
                        }
                        selectPiece(*part,true);
                        if(reshape_)reshape_->shown=stretch_;
                        hoveredSegment_=part;
                        InvalidateRect(window,nullptr,FALSE);
                    }
                    return 0;
                }
                if(dragStart_){
                    SetCursor(LoadCursorW(nullptr,IDC_SIZENS));
                    if(w&MK_LBUTTON)dragHill(window,mouse.y);
                    return 0;
                }
                updateEditorHover(window,mouse);
            }else if(dragging_){seek(int(short(LOWORD(l))));InvalidateRect(window,nullptr,FALSE);}
            return 0;
        case WM_MOUSELEAVE:
            if(drawing_&&!drawing_->drag)drawing_->hover.reset();
            if(reshape_&&!reshape_->drag)reshape_->hover.reset();
            hoveredCorner_.reset();
            hoveredSegment_.reset();hoveredPoint_.reset();hoveredTool_.reset();InvalidateRect(window,nullptr,FALSE);return 0;
        case WM_CAPTURECHANGED:
            pendingMove_.reset();
            if(drawing_&&drawing_->drag){
                drawing_->drag.reset();
                drawing_->error.clear();
                InvalidateRect(window,nullptr,FALSE);
            }
            if(drawing_&&drawing_->dragging){
                drawing_->dragging=false;
                drawing_->reject(L"Drawing interrupted. Drag from the last square to continue.");
                InvalidateRect(window,nullptr,FALSE);
            }
            if(reshape_&&reshape_->dragging){
                reshape_->dragging=false;
                previewMove(window,reshape_->start);
            }
            if(reshape_&&reshape_->drag){
                reshape_->drag.reset();
                reshape_->error.clear();
                InvalidateRect(window,nullptr,FALSE);
            }
            if(draggingCorner_)finishCornerDrag(window);
            selecting_=false;
            if(dragStart_){finishHillDrag();InvalidateRect(window,nullptr,FALSE);}
            dragging_=false;return 0;
        case WM_LBUTTONUP:{
            const POINT release{int(short(LOWORD(l))),int(short(HIWORD(l)))};
            if(drawing_){if(drawing_->dragging||drawing_->drag)traceStroke(window,release,true);return 0;}
            if((reshape_&&reshape_->busy())||(selecting_&&startDirectMove(window,release))){
                dragRoad(window,release,true);
                return 0;
            }
            if(pendingMove_){
                selectPiece(*pendingMove_);
                pendingMove_.reset();
            }
            if(draggingCorner_){
                const POINT mouse{int(short(LOWORD(l))),int(short(HIWORD(l)))};
                dragCorner(window,mouse);
                finishCornerDrag(window,true);
                updateEditorHover(window,mouse);
                return 0;
            }
            if(selecting_){
                const POINT mouse{int(short(LOWORD(l))),int(short(HIWORD(l)))};
                if(const auto part=mapView_.hit(editor_->map,mouse))selectPiece(*part,true);
                if(reshape_)reshapeRoad(window,stretch_.pieceAt(stretch_.size()/2),reshape_->whole);
                selecting_=false;
                ReleaseCapture();
                InvalidateRect(window,nullptr,FALSE);
            }
            if(dragStart_){
                finishHillDrag();ReleaseCapture();
                updateEditorHover(window,{int(short(LOWORD(l))),int(short(HIWORD(l)))});
                InvalidateRect(window,nullptr,FALSE);
            }
            if(dragging_){dragging_=false;ReleaseCapture();}return 0;
        }
        case WM_PAINT:paint(window);return 0;
        case WM_DESTROY:gradient_.reset();PostQuitMessage(0);return 0;
        default:return DefWindowProcW(window,message,w,l);
        }
    }
    static LRESULT CALLBACK procedure(HWND window,UINT message,WPARAM w,LPARAM l){
        Window* self=reinterpret_cast<Window*>(GetWindowLongPtrW(window,GWLP_USERDATA));
        if(message==WM_NCCREATE){self=static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
        if(!self)return DefWindowProcW(window,message,w,l);
        try{return self->message(window,message,w,l);}catch(const std::exception& e){MessageBoxA(window,e.what(),"Native replay rendering failed",MB_ICONERROR|MB_OK);DestroyWindow(window);return 0;}
    }
};
} // namespace
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show){
    Options options;std::unique_ptr<Scene> scene;
    try{
        options=parse();std::filesystem::create_directories(options.trace.parent_path());
        scene=std::make_unique<Scene>();
        if(options.live){
            LittleRampDraft applied;
            loadLiveScene(*scene,options,applied);
            unsigned presentations=0;
            if(options.headless){
                if(options.assetPack.empty())presentations=scene->verifyLiveReplay(options.inputs,options.reference,options.trace);
                else for(unsigned tick=0;tick<options.startupSteps;++tick){
                    if(!scene->stepLive(tick<options.startupSteps*3/4?1:2))break;
                    scene->renderLive(0.5);++presentations;if(scene->liveTerminal())break;
                }
            }
            report(options,scene.get(),{},presentations);
            if(options.headless)return 0;
            SetProcessDPIAware();Window window(scene,options,applied);const auto result=window.run(instance,show);
            report(options,scene.get(),{},0,{},&window.timing());return result;
        }
        scene->load(options.chip,options.payload,options.inputs,options.reference,options.trace);
        if(!options.audioWav.empty())exportAudio(*scene,options.audioWav);
        // Exercise every camera and suspension state before accepting a headless
        // check. Snapshot export alone would leave most seek positions untested.
        unsigned renderedFrames=0;RenderCoverage coverage;InterpolationCheck smooth;
        if(options.headless){
            std::vector<std::uint64_t> exactHashes;
            for(unsigned tick=0;tick<scene->frames().size();++tick){exactHashes.push_back(pixelHash(scene->render(tick)));coverage.add(scene->statistics());++renderedFrames;}
            const auto started=std::chrono::steady_clock::now();
            const auto last=double(scene->frames().size()-1);
            const auto intervals=unsigned(std::ceil(last*scr::runtime::gameplayTickSeconds*scr::runtime::presentationHz-1e-9));
            std::vector<std::pair<double,std::uint64_t>> seekChecks;
            for(unsigned sample=0;sample<=intervals;++sample){
                const double position=std::min(last,double(sample)/(scr::runtime::gameplayTickSeconds*scr::runtime::presentationHz));
                const auto hash=pixelHash(scene->renderInterpolated(position));++smooth.samples;
                if(sample%37==0)seekChecks.push_back({position,hash});
                if(hash!=exactHashes[unsigned(position)]&&hash!=exactHashes[std::min(unsigned(position)+1,unsigned(last))])++smooth.changedSamples;
            }
            for(auto sample=seekChecks.rbegin();sample!=seekChecks.rend();++sample){
                if(pixelHash(scene->renderInterpolated(sample->first))!=sample->second)throw std::runtime_error("Interpolated replay depends on seek order");
                ++smooth.seekSamples;
            }
            for(unsigned tick=0;tick<scene->frames().size();++tick){
                if(pixelHash(scene->renderInterpolated(tick))!=exactHashes[tick])throw std::runtime_error("Interpolated rendering changed an exact verified frame");
                ++smooth.exactEndpoints;
            }
            smooth.milliseconds=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
        }
        std::vector<ExportedFrame> images;
        if(!options.snapshots.empty()){
            if(options.framesDirectory.empty())throw std::runtime_error("Frame export requires --frames-dir");
            std::filesystem::create_directories(options.framesDirectory);
            for(auto tick:options.snapshots){if(tick>=scene->frames().size())throw std::runtime_error("Requested snapshot exceeds replay");scene->render(tick);
                std::ostringstream name;name<<"frame-"<<std::setw(4)<<std::setfill('0')<<tick<<".bmp";const auto path=options.framesDirectory/name.str();scene->saveBitmap(path);images.push_back({tick,path,scene->statistics()});}
        }
        std::vector<ExportedSmoothFrame> smoothImages;
        if(!options.smoothSnapshots.empty()){
            if(options.framesDirectory.empty())throw std::runtime_error("Interpolated export requires --frames-dir");
            std::filesystem::create_directories(options.framesDirectory);
            for(auto position:options.smoothSnapshots){
                if(!std::isfinite(position)||position<0||position>scene->frames().size()-1)throw std::runtime_error("Interpolated snapshot exceeds replay");
                scene->renderInterpolated(position);std::ostringstream name;name<<"interpolated-"<<std::fixed<<std::setprecision(3)<<position<<".bmp";
                const auto path=options.framesDirectory/name.str();scene->saveBitmap(path);smoothImages.push_back({position,path});
            }
        }
        report(options,scene.get(),images,renderedFrames,{},nullptr,coverage,smooth,smoothImages);if(options.headless)return 0;
        SetProcessDPIAware();Window window(scene,options);return window.run(instance,show);
    }catch(const std::exception& e){
        try{report(options,scene.get(),{},0,e.what());}catch(...){}
        if(!options.headless)MessageBoxA(nullptr,e.what(),"Cannot start native replay",MB_ICONERROR|MB_OK);return 1;
    }
}
