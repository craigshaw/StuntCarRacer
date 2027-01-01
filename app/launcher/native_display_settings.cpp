#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "launcher/native_display_settings.h"
#include "persistence/player_preferences.h"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace scr::runtime {
namespace {
constexpr unsigned displayVersion=14;
constexpr std::string_view bindingKeys[]{"original-keys=","original-pad=","modern-keys=","modern-pad="};
bool readSlots(std::istream& input,unsigned index,DriveSlots& slots){
    std::string line;
    const auto prefix=bindingKeys[index];
    if(!std::getline(input,line)||line.compare(0,prefix.size(),prefix)!=0)return false;
    const char* cursor=line.data()+prefix.size();
    const auto end=line.data()+line.size();
    for(unsigned n=0;n<slots.size();++n){
        if(n&&(cursor==end||*cursor++!=','))return false;
        const auto parsed=std::from_chars(cursor,end,slots[n]);
        if(parsed.ec!=std::errc{})return false;
        cursor=parsed.ptr;
    }
    return cursor==end&&validBindings(slots,index%2!=0);
}
void validatePath(const std::filesystem::path& path){
    if(path.extension()!=L".ini")throw std::invalid_argument("Display preferences require an .ini file");
}
std::optional<NativeDisplayPreferences> parseDocument(std::istream& input,bool managed){
    NativeDisplayPreferences preferences;
    std::string header,full,scale,motion,extra;
    if(!std::getline(input,header)||!std::getline(input,full)||!std::getline(input,scale)||!std::getline(input,motion))return {};
    constexpr std::string_view headerPrefix="SCR display ";
    if(header.compare(0,headerPrefix.size(),headerPrefix)!=0||header.size()==headerPrefix.size()||header[headerPrefix.size()]=='0')return {};
    unsigned version{};
    const auto end=header.data()+header.size();
    const auto parsedVersion=std::from_chars(header.data()+headerPrefix.size(),end,version);
    if(parsedVersion.ec!=std::errc{}||parsedVersion.ptr!=end||version>displayVersion)return {};
    const bool current=version>=4;
    if((full!="fullscreen=0"&&full!="fullscreen=1")||
       (motion!="interpolate=0"&&motion!="interpolate=1"))return {};
    if(scale=="scaling=integer")preferences.scaling=NativeScaling::Integer;
    else if(current&&scale=="scaling=fit")preferences.scaling=NativeScaling::Fit;
    else if(current&&scale=="scaling=stretch")preferences.scaling=NativeScaling::Stretch;
    else if(!current&&scale=="scaling=sharp")preferences.scaling=NativeScaling::Fit;
    else if(!current&&scale=="scaling=smooth"){preferences.scaling=NativeScaling::Fit;preferences.filtering=NativeFiltering::Bilinear;}
    else return {};
    // Version 1 predates control presets. Keep its display choices and use
    // the faithful controls until the player explicitly selects Modern.
    if(version>=2){
        std::string controls;if(!std::getline(input,controls))return {};
        if(controls=="controls=modern")preferences.controls=DriveControlPreset::Modern;
        else if(controls!="controls=original")return {};
    }
    if(version>=3){
        std::string navigation;if(!std::getline(input,navigation))return {};
        if(navigation=="navigation=original")preferences.navigation=NativeMenuNavigation::Original;
        else if(navigation!="navigation=responsive")return {};
    }
    if(current){
        std::string filtering,integer;
        if(!std::getline(input,filtering)||!std::getline(input,integer))return {};
        if(filtering=="filtering=bilinear")preferences.filtering=NativeFiltering::Bilinear;
        else if(filtering!="filtering=nearest")return {};
        const std::string prefix="integer-scale=";
        if(integer.compare(0,prefix.size(),prefix)!=0)return {};
        const auto first=integer.data()+prefix.size(),last=integer.data()+integer.size();
        const auto parsed=std::from_chars(first,last,preferences.integerScale);
        if(parsed.ec!=std::errc{}||parsed.ptr!=last||preferences.integerScale>maximumIntegerScale)return {};
    }
    if(version==5){
        std::string view;if(!std::getline(input,view))return {};
        if(view=="view=widescreen")preferences.view=NativeView::Extended;
        else if(view!="view=original")return {};
    }
    if(version>=6){
        std::string aspect;if(!std::getline(input,aspect)||aspect.rfind("aspect=",0)!=0)return {};
        const auto key=std::string_view(aspect).substr(7);
        const auto choice=std::find_if(std::begin(displayViews),std::end(displayViews),[&](const auto& item){
            return version>=item.firstVersion&&key==item.key;
        });
        if(choice==std::end(displayViews))return {};
        preferences.view=choice->view;
    }
    if(version>=9){std::string ghost;if(!std::getline(input,ghost)||(ghost!="practice-ghost=0"&&ghost!="practice-ghost=1"))return {};preferences.practiceGhost=ghost=="practice-ghost=1";}
    if(version>=10){std::string timing;if(!std::getline(input,timing))return {};
        if(timing=="timing=original")preferences.timing=TimingCategory::Original;else if(timing!="timing=enhanced")return {};}
    if(version>=14){
        unsigned index=0;
        for(auto& map:preferences.bindings){
            if(!readSlots(input,index++,map.keyboard)||!readSlots(input,index++,map.gamepad))return {};
        }
    }
    // RecompLauncher can append the new key to a v12 file before the first
    // launch after an update, including after the saved folder selections.
    bool haveCage=false;
    while(std::getline(input,extra)){
        if(extra.empty()||playerSelectionLine(extra))continue;
        if(haveCage||(version<13&&!(managed&&version==12)))return {};
        if(extra=="translucent-roll-cage=0")preferences.translucentRollCage=false;
        else if(extra!="translucent-roll-cage=1")return {};
        haveCage=true;
    }
    if(version>=13&&!haveCage)return {};
    preferences.fullscreen=full=="fullscreen=1";preferences.interpolate=motion=="interpolate=1";return preferences;
}
std::string displayDocument(const NativeDisplayPreferences& preferences,bool managed){
    if(preferences.integerScale>maximumIntegerScale)return {};
    const auto index=displayViewIndex(preferences.view);
    if(index==std::size(displayViews))return {};
    // Managed files expose all keys for external edits. Standalone can keep
    // the older format while the cage uses its original translucent style.
    const auto version=preferences.bindings!=NativeDisplayPreferences{}.bindings?displayVersion:
        managed||!preferences.translucentRollCage?13u:std::max(11u,displayViews[index].firstVersion);
    std::ostringstream output;output<<"SCR display "<<version<<"\nfullscreen="<<preferences.fullscreen<<"\nscaling=";
    switch(preferences.scaling){case NativeScaling::Integer:output<<"integer";break;
        case NativeScaling::Fit:output<<"fit";break;case NativeScaling::Stretch:output<<"stretch";break;default:return {};}
    output<<"\ninterpolate="<<preferences.interpolate<<"\ncontrols=";
    switch(preferences.controls){case DriveControlPreset::Original:output<<"original";break;
        case DriveControlPreset::Modern:output<<"modern";break;default:return {};}
    output<<"\nnavigation=";
    switch(preferences.navigation){case NativeMenuNavigation::Original:output<<"original";break;
        case NativeMenuNavigation::Responsive:output<<"responsive";break;default:return {};}
    output<<"\nfiltering=";
    switch(preferences.filtering){case NativeFiltering::NearestNeighbour:output<<"nearest";break;
        case NativeFiltering::Bilinear:output<<"bilinear";break;default:return {};}
    output<<"\ninteger-scale="<<preferences.integerScale<<"\naspect="<<displayViews[index].key;
    output<<"\npractice-ghost="<<preferences.practiceGhost<<"\ntiming=";
    switch(preferences.timing){case TimingCategory::Original:output<<"original";break;case TimingCategory::Enhanced:output<<"enhanced";break;default:return {};}
    if(version>=14){
        unsigned key=0;
        for(const auto& map:preferences.bindings){
            if(!validBindings(map.keyboard,false)||!validBindings(map.gamepad,true))return {};
            for(const auto* slots:{&map.keyboard,&map.gamepad}){
                output<<'\n'<<bindingKeys[key++];
                for(unsigned n=0;n<slots->size();++n)output<<(n?",":"")<<(*slots)[n];
            }
        }
    }
    if(version>=13)output<<"\ntranslucent-roll-cage="<<preferences.translucentRollCage;
    output<<'\n';return output.str();
}
// Before Easy Setup, RecompLauncher can create a file containing only the
// keys the player changed. Fill missing keys in native order and use the
// same value checks as a complete document. Never repair a versioned file here.
std::optional<NativeDisplayPreferences> firstRunEdits(std::istream& input){
    std::map<std::string,std::string> edits;
    std::string line;
    while(std::getline(input,line)){
        if(line.empty())continue;
        const auto split=line.find('=');
        if(split==std::string::npos||!edits.emplace(line.substr(0,split),line).second)return {};
    }
    if(edits.empty()||!input.eof())return {};
    std::istringstream defaults(displayDocument({},true));
    std::stringstream complete;
    while(std::getline(defaults,line)){
        const auto split=line.find('=');
        const auto edit=edits.find(line.substr(0,split));
        if(split!=std::string::npos&&edit!=edits.end()){
            line=edit->second;edits.erase(edit);
        }
        complete<<line<<'\n';
    }
    if(!edits.empty())return {};
    return parseDocument(complete,true);
}
} // namespace
std::optional<NativeDisplayPreferences> readDisplayPreferences(const std::filesystem::path& path,bool managed){
    std::lock_guard<std::mutex> lock(playerPreferencesMutex());
    validatePath(path);
    std::error_code error;const auto size=std::filesystem::file_size(path,error);
    if(error||size>8192)return {}; // Same bound as the shared selection store.
    std::ifstream input(path);
    if(managed&&input.peek()!='S')return firstRunEdits(input);
    return parseDocument(input,managed);
}
NativeDisplayPreferences loadDisplayPreferences(const std::filesystem::path& path,bool managed){
    return readDisplayPreferences(path,managed).value_or(NativeDisplayPreferences{});
}
bool saveDisplayPreferences(const std::filesystem::path& path,const NativeDisplayPreferences& preferences,bool managed){
    validatePath(path);
    const auto document=displayDocument(preferences,managed);
    return !document.empty()&&saveDisplayDocument(path,document);
}
const wchar_t* scalingName(NativeScaling scaling)noexcept{
    switch(scaling){case NativeScaling::Fit:return L"Fit";case NativeScaling::Stretch:return L"Stretch";default:return L"Integer";}
}
const wchar_t* filteringName(NativeFiltering filtering)noexcept{return filtering==NativeFiltering::Bilinear?L"Bilinear":L"Nearest neighbour";}
std::wstring integerScaleName(unsigned scale){return scale?std::to_wstring(scale)+L"×":L"Auto";}
unsigned displayViewIndex(NativeView view)noexcept{
    for(unsigned i=0;i<std::size(displayViews);++i)if(displayViews[i].view==view)return i;
    return unsigned(std::size(displayViews));
}
const wchar_t* viewName(NativeView view)noexcept{
    const auto index=displayViewIndex(view);
    return displayViews[index<std::size(displayViews)?index:0].label;
}
std::array<PresentationRectangle,2> splitViewports(int width,int height)noexcept{
    // Adjacent views when each has room for at least 4:3. Give the odd
    // pixel to the second viewport, including during interactive resize.
    if(3LL*width>=8LL*height)return {{{0,0,width/2,height},{width/2,0,width-width/2,height}}};
    return {{{0,0,width,height/2},{0,height/2,width,height-height/2}}};
}
NativeView raceViewForDisplay(NativeView view,int width,int height)noexcept{
    if(view!=NativeView::AutoNative)return view;
    // Use the smallest canvas that covers this aperture. Its projection,
    // cockpit and fade capture all share the same fixed-size render path.
    if(width<=0||height<=0||3LL*width<=4LL*height)return NativeView::Extended;
    const auto required=std::int64_t(width)*originalDisplayHeight;
    if(required<=std::int64_t(height)*widescreenCanvasWidth)return NativeView::Widescreen;
    if(required<=std::int64_t(height)*cinemaCanvasWidth)return NativeView::Cinema;
    return NativeView::Ultrawide;
}
namespace {
struct Aspect {
    int x,y;
    int widthAt(int height)const{return int((std::int64_t(height)*x+y/2)/y);}
    unsigned largestScale(int width,int height)const{
        // Round only the final width. For example, 853 pixels still admit
        // 32:9 at 1x, but 3x must measure 2560 rather than 3 * 853.
        const auto byWidth=(std::int64_t(width)*y+(y-1)/2)/(std::int64_t(originalDisplayHeight)*x);
        return unsigned(std::min<std::int64_t>(height/originalDisplayHeight,byWidth));
    }
};
Aspect displayAspect(NativeView view,int width,int height,int sourceWidth){
    // Menus and saved finish images always use the original canvas. A fade can
    // retain the previous canvas briefly if the window changes size mid-fade.
    if(sourceWidth==raceCanvasWidth)return {4,3};
    if(view==NativeView::AutoNative){
        if(width<=0||height<=0||3LL*width<=4LL*height)return {4,3};
        if(sourceWidth==ultrawideCanvasWidth&&9LL*width>32LL*height)return {32,9};
        if(1LL*width*originalDisplayHeight>1LL*sourceWidth*height)return {sourceWidth,originalDisplayHeight};
        return {width,height};
    }
    if(sourceWidth==widescreenCanvasWidth)return {16,9};
    if(sourceWidth==cinemaCanvasWidth)return {21,9};
    return {32,9};
}
}
int displayWidthAtScale(NativeView view,unsigned scale,int width,int height)noexcept{
    const int sourceWidth=viewWidth(raceViewForDisplay(view,width,height));
    return displayAspect(view,width,height,sourceWidth).widthAt(originalDisplayHeight*int(scale));
}
PresentationRectangle displayRectangle(int width,int height,const NativeDisplayPreferences& preferences,int sourceWidth){
    if(width<=0||height<=0)return {};
    if(preferences.scaling==NativeScaling::Stretch)return {0,0,width,height};
    if(!sourceWidth)sourceWidth=viewWidth(raceViewForDisplay(preferences.view,width,height));
    const auto aspect=displayAspect(preferences.view,width,height,sourceWidth);
    if(preferences.scaling==NativeScaling::Integer){
        const auto maximum=aspect.largestScale(width,height);
        if(maximum){
            const auto scale=preferences.integerScale?std::min(maximum,preferences.integerScale):maximum;
            const int h=originalDisplayHeight*int(scale),w=aspect.widthAt(h);
            return {(width-w)/2,(height-h)/2,w,h};
        }
    }
    return fitPresentationImage(aspect.x,aspect.y,width,height,false);
}
PresentationRectangle displayCanvas(const PresentationRectangle& fit,int sourceWidth,const NativeDisplayPreferences& preferences){
    if(sourceWidth==raceCanvasWidth||fit.width<=0||fit.height<=0)return fit;
    // Centre the full canvas behind the clip rectangle. Only the added scenery
    // can be cropped. Stretch still acts on the selected aperture.
    const auto aspect=displayAspect(preferences.view,fit.width,fit.height,sourceWidth);
    const auto divisor=1LL*originalDisplayHeight*aspect.x;
    const int width=int((1LL*fit.width*sourceWidth*aspect.y+divisor/2)/divisor);
    return {fit.x+(fit.width-width)/2,fit.y,width,fit.height};
}
NativeDisplayPreferences originalPreferences()noexcept{
    NativeDisplayPreferences prefs;
    prefs.navigation=NativeMenuNavigation::Original;
    prefs.timing=TimingCategory::Original;
    return prefs;
}
void changeDisplayPreference(NativeDisplayPreferences& preferences,unsigned row,int direction){
    if(row==0)preferences.fullscreen=!preferences.fullscreen;
    else if(row==1)preferences.scaling=NativeScaling((unsigned(preferences.scaling)+(direction<0?2:1))%3);
    else if(row==2)preferences.interpolate=!preferences.interpolate;
    else if(row==3)preferences.controls=preferences.controls==DriveControlPreset::Original?DriveControlPreset::Modern:DriveControlPreset::Original;
    else if(row==4)preferences.navigation=preferences.navigation==NativeMenuNavigation::Responsive?NativeMenuNavigation::Original:NativeMenuNavigation::Responsive;
    else if(row==6){
        constexpr auto count=std::size(displayViews);
        const auto step=direction<0?count-1:1;
        preferences.view=displayViews[(displayViewIndex(preferences.view)+step)%count].view;
    }
    else if(row==7)preferences.practiceGhost=!preferences.practiceGhost;
    else if(row==8)preferences.timing=preferences.timing==TimingCategory::Original?TimingCategory::Enhanced:TimingCategory::Original;
    else if(row==rollCageRow)preferences.translucentRollCage=!preferences.translucentRollCage;
    else if(row==5){
        if(preferences.scaling==NativeScaling::Integer)preferences.integerScale=(preferences.integerScale+(direction<0?maximumIntegerScale:1))%(maximumIntegerScale+1);
        else preferences.filtering=preferences.filtering==NativeFiltering::NearestNeighbour?NativeFiltering::Bilinear:NativeFiltering::NearestNeighbour;
    }
}
unsigned displayPadNavigation(const DrivePad& pad)noexcept{
    if(!pad.connected)return 0;
    return (((pad.buttons&0x0001)||pad.y>16000)?1u:0u)|(((pad.buttons&0x0002)||pad.y<-16000)?2u:0u)|
        (((pad.buttons&0x0004)||pad.x<-16000)?4u:0u)|(((pad.buttons&0x0008)||pad.x>16000)?8u:0u)|
        ((pad.buttons&0x1000)?16u:0u)|((pad.buttons&0x2000)?32u:0u);
}
void NativeDisplaySettings::openSettings(unsigned held){
    if(page_==NativeDisplayPage::Settings)return;
    returnPage_=page_;before_=preferences_;page_=NativeDisplayPage::Settings;selected_=0;previous_=held;
}
bool gameMenuShortcut(unsigned key,bool textEntry,bool raceScreen,bool modeChooser)noexcept{
    return key==VK_ESCAPE?(raceScreen||modeChooser):key=='P'&&!textEntry;
}
unsigned NativeDisplaySettings::optionCount()const noexcept{
    switch(page_){
    case NativeDisplayPage::Pause:return 3u+canLeaveRace()+canRestartPractice()+clearGhost_;
    case NativeDisplayPage::Settings:return 0; // Native tab controls own focus.
    case NativeDisplayPage::QuitConfirmation:
    case NativeDisplayPage::ClearGhostConfirmation:return 2;
    default:return 0;
    }
}
void NativeDisplaySettings::openGameMenu(NativeRaceMenu race,unsigned held,NativeQuitContext context){
    raceMenu_=race;quitContext_=context;page_=NativeDisplayPage::Pause;selected_=0;previous_=held;action_=NativeDisplayAction::None;
}
void NativeDisplaySettings::pause(unsigned held){openGameMenu(NativeRaceMenu::Competitive,held);}
void NativeDisplaySettings::suspendRace(unsigned held,NativeRaceMenu race,NativeQuitContext context){
    raceMenu_=race;quitContext_=context;
    if(page_==NativeDisplayPage::Settings){returnPage_=NativeDisplayPage::Pause;previous_=held;}
    else if(page_!=NativeDisplayPage::QuitConfirmation&&page_!=NativeDisplayPage::ClearGhostConfirmation)openGameMenu(race,held,context);
}
void NativeDisplaySettings::back(){
    if(page_==NativeDisplayPage::Settings){preferences_=before_;page_=returnPage_;selected_=page_==NativeDisplayPage::Pause?1:0;}
    else if(page_==NativeDisplayPage::QuitConfirmation){page_=NativeDisplayPage::Pause;selected_=optionCount()-1;}
    else if(page_==NativeDisplayPage::ClearGhostConfirmation){page_=NativeDisplayPage::Pause;selected_=optionCount()-2;}
    else if(page_==NativeDisplayPage::Pause)page_=NativeDisplayPage::Closed;
}
void NativeDisplaySettings::applied(){
    if(page_==NativeDisplayPage::Settings){page_=returnPage_;selected_=page_==NativeDisplayPage::Pause?1:0;}
}
void NativeDisplaySettings::navigate(unsigned controls){
    if(waitForRelease_){previous_=controls;if(controls==0)waitForRelease_=false;return;}
    const auto pressed=controls&~previous_;previous_=controls;if(!blocksGame()||page_==NativeDisplayPage::Settings)return;
    if(pressed&32){back();return;}
    const unsigned count=optionCount();
    if(pressed&1)selected_=(selected_+count-1)%count;
    else if(pressed&2)selected_=(selected_+1)%count;
    if(page_==NativeDisplayPage::Pause){
        if(pressed&16){
            if(selected_==0)back();
            else if(selected_==1)openSettings(controls);
            else if(canRestartPractice()&&selected_==2){action_=NativeDisplayAction::RestartPractice;page_=NativeDisplayPage::Closed;}
            else if(canLeaveRace()&&selected_==2u+canRestartPractice()){action_=NativeDisplayAction::LeaveRace;page_=NativeDisplayPage::Closed;}
            else if(clearGhost_&&selected_==count-2){page_=NativeDisplayPage::ClearGhostConfirmation;selected_=0;}
            else{page_=NativeDisplayPage::QuitConfirmation;selected_=0;}
        }
        return;
    }
    if(page_==NativeDisplayPage::QuitConfirmation){
        if(pressed&16){if(selected_==0)back();else{action_=NativeDisplayAction::Quit;page_=NativeDisplayPage::Closed;}}
        return;
    }
    if(page_==NativeDisplayPage::ClearGhostConfirmation){
        if(pressed&16){if(selected_==0)back();else{action_=NativeDisplayAction::ClearGhost;page_=NativeDisplayPage::Pause;selected_=0;}}
        return;
    }
}
} // namespace scr::runtime
