#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "little_ramp_draft.h"
#include "little_ramp_road.h"
#include "persistence/career_file_io.h"
#include "persistence/windows_file_path.h"
#include "presentation/native_track_preview.h"
#include "race/native_race_initialization.h"
#include "race/race_scene.h"
#include "state/draw_bridge_adapter.h"
#include "state/race_restart_adapter.h"
#include "state/track_progress_adapter.h"
#include "render/near_track_geometry.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>

namespace scr::replay {
GridCell LittleRampLayout::handle(Corner corner)const{
    const int bottom=15-int(bottomUp),right=15-int(rightIn);
    if(corner==Corner::BottomLeft)return {int(bottomUp),bottom};
    if(corner==Corner::TopRight)return {right,int(rightIn)};
    return {right,bottom};
}
std::optional<LittleRampLayout> LittleRampLayout::destination(Corner corner,GridCell cell)const{
    if(road||cell.column<0||cell.column>15||cell.row<0||cell.row>15)return {};
    auto target=*this;
    if(corner!=Corner::TopRight)target.bottomUp=15-cell.row;
    if(corner!=Corner::BottomLeft)target.rightIn=15-cell.column;
    const auto handle=target.handle(corner);
    if(!target.valid()||handle.column!=cell.column||handle.row!=cell.row)return {};
    return target;
}

namespace {
namespace geometry=state::drawBridge;
constexpr unsigned trackBankEnd=0x1fe2c; // Difficulty tables follow the eight track records.
// Each bank value is the vertical distance from the stock centre line
// to either road edge. Both arrays follow the direction of the lap.
using Heights=std::array<int,14>;
constexpr Heights level(int height){
    Heights values{};
    for(auto& value:values)value=height;
    return values;
}
struct ElevationSlot {
    unsigned segment,last;
    Heights centre,bank{};
};
constexpr ElevationSlot road[]={
    {0,8,{40,40,41,43,45,48,51,20,20}},
    {1,8,{20,20,20,20,60,60,60,60,60}},
    {2,8,{60,60,61,63,66,69,73,78,83}},
    {3,8,{83,91,99,107,115,123,131,139,147}},
    {4,8,{147,155,163,171,179,187,195,203,211}},
    {5,8,{211,217,223,229,232,233,234,234,234}},
    {6,8,level(234)},{7,8,level(234)},
    {8,8,{234,234,234,234,234,234,234,233,231}},
    {9,8,{231,229,227,224,221,217,213,209,205}},
    {10,8,{205,201,197,193,189,185,181,177,173},{0,2,4,6,8,10,12,14,16}},
    {11,9,{173,169,165,161,157,153,149,145,141,137},{16,18,19,19,19,19,19,19,19,19}},
    {12,9,{137,133,129,125,121,117,113,109,105,101},{19,19,19,19,19,19,19,19,18,16}},
    {13,8,{101,97,93,89,85,81,77,73,69},{16,14,12,10,8,6,4,2,0}},
    {14,8,{69,65,61,57,53,50,47,45,43}},
    {15,8,{43,41,40,40,40,40,40,40,40}},
    {16,8,level(40)},{17,8,level(40)},{18,8,level(40)},{19,8,level(40)},
    {20,8,level(40)},{21,8,level(40)},{22,8,level(40)},{23,8,level(40)},
    {24,8,level(40),{0,2,4,6,8,10,12,14,16}},
    {25,9,level(40),{16,18,19,19,19,19,19,19,19,19}},
    {26,9,level(40),{19,19,19,19,19,19,19,19,19,19}},
    {27,8,level(40),{19,19,19,19,19,19,19,18,16}},
    {28,13,level(40),{16,14,12,10,8,6,4,2,0,0,0,0,0,0}},
    {29,11,level(40)},{30,11,level(40)},{31,11,level(40)},
    {32,11,{40,41,43,46,50,55,60,65,70,75,80,85}},
    {36,11,{50,46,43,41,40,40,40,40,40,40,40,40}},
    {37,11,level(40)},{38,11,level(40)},
    {39,13,level(40),{0,0,0,0,0,1,2,4,6,8,10,12,14,16}},
    {40,8,level(40),{16,18,19,19,19,19,19,19,19}},
    {41,9,level(40),{19,19,19,19,19,19,19,19,19,19}},
    {42,9,level(40),{19,19,19,19,19,19,19,19,18,16}},
    {43,8,level(40),{16,14,12,10,8,6,4,2,0}}
};
// A long stretch repeatedly looks up each sample's piece while dragging.
constexpr auto bySegment=[]{
    std::array<const ElevationSlot*,pieceCount> slots{};
    for(const auto& slot:road)slots[slot.segment]=&slot;
    return slots;
}();
const ElevationSlot& slotFor(unsigned segment){
    if(segment>=bankKey&&segment<roadKeyLimit){
        static constexpr auto banks=[]{
            std::array<ElevationSlot,pieceCount> slots{};
            for(const auto& s:road)slots[s.segment]={bankKey+s.segment,s.last,level(40),s.bank};
            return slots;
        }();
        return banks[segment-bankKey];
    }
    if(segment>=pieceCount&&segment<roadKeyLimit){
        static constexpr ElevationSlot flat[]={{0,8,level(40)},{0,9,level(40)},{0,11,level(40)},{0,13,level(40)}};
        return flat[(segment-pieceCount)%4];
    }
    if(elevationSegment(segment))return *bySegment[segment];
    throw std::invalid_argument("Expected an editable Little Ramp road piece");
}
int firstDraftVersion(unsigned segment){
    if(segment<6||segment==32||segment==36||segment>=39)return 8;
    if(segment>=8&&segment<=15)return 7; // P12 through L16
    if(segment>=24&&segment<=28)return 5; // C16 through B13
    return 2;
}
// Keep the old exit spelling for joins previously saved at E10 and L3.
// Editing those ends alone can still use an older draft version.
LittleRampDraft::Point filePoint(LittleRampDraft::Point point){
    const auto [s,p]=point;
    if(!p&&(s==32||s==39))return {s-1,lastPoint(s-1)};
    return point;
}
int draftVersion(const LittleRampDraft& draft){
    if(!draft.banks.empty())return 13;
    if(draft.layout.road)return draft.layout.road->details?12:11;
    if(draft.layout.moved())return draft.layout==LittleRampLayout{1,0}?9:10;
    int version=draft.samples.empty()?1:6;
    for(const auto& entry:draft.samples)version=std::max(version,firstDraftVersion(entry.first.first));
    for(const auto& [key,value]:draft.points){
        const auto [s,p]=filePoint(key);
        version=std::max(version,firstDraftVersion(s));
        if(value!=std::trunc(value))version=std::max(version,6);
        else if(p!=centrePoint(s)||!value||std::abs(value)>legacyHillOffset||int(value)%hillStepHeight)
            version=std::max(version,3);
    }
    return version;
}
LittleRampDraft::Point pointKey(unsigned segment,unsigned sample,const LittleRampLayout& layout){
    const auto last=lastPoint(segment);
    if(sample>last)throw std::invalid_argument("Point outside Little Ramp road piece");
    if(sample==last&&elevationSegment(layout.next(segment)))return {layout.next(segment),0};
    return {segment,sample};
}
// Keep all five native fractional bits, including at shared joins.
double quantize(double height,bool wholeUnits=false){
    return wholeUnits?std::round(height):std::round(height*32)/32;
}
std::string heightText(double height){
    // A 1/32 multiple needs at most five decimal places. Keep the file
    // readable and independent of the machine's decimal separator.
    char buffer[24];
    const auto end=std::to_chars(buffer,buffer+sizeof(buffer),height==0?0.0:height,std::chars_format::fixed);
    return {buffer,end.ptr};
}
double interpolate(double a,double b,int t,int length,bool wholeUnits=false){
    return quantize((a*(length-t)+b*t)/length,wholeUnits);
}

int readSteps(std::istream& in,const char* label){
    std::string key;
    int steps{};
    if(!(in>>key>>steps)||key!=label||steps<0||steps>maximumRampSteps)
        throw std::runtime_error(std::string("Little Ramp draft expects ")+label+" followed by 0..4");
    return steps;
}

// Little Ramp uses these profiles on both road edges of segments 33 and 35.
// Each profile has 12 samples. Keep both segment seams and the original gap
// flags. A height step is one 32-unit increment in the native compact encoding.
unsigned profileStart(const NativeMemory& memory,unsigned profile){
    return geometry::geometryAddress(geometry::readWord(memory,0x1efa2+2*profile));
}
int compactHeight(std::uint8_t sample){return ((sample&15)<<3)|((sample>>4)&7);}
std::uint8_t encodeSample(int height,bool edge){
    if(height<0||height>127)throw std::runtime_error("Little Ramp height exceeds the compact profile");
    return std::uint8_t((edge?0x80:0)|((height&7)<<4)|(height>>3));
}
void raiseSample(NativeMemory& memory,unsigned start,unsigned section,int steps){
    auto& sample=memory.at(start+section);
    sample=encodeSample(compactHeight(sample)+steps,(sample&0x80)!=0);
}
void validate(const LittleRampDraft& draft){
    if(!draft.layout.valid())throw std::invalid_argument("Invalid Little Ramp corner positions");
    if(draft.takeoff<0||draft.takeoff>maximumRampSteps||draft.landing<0||draft.landing>maximumRampSteps)
        throw std::invalid_argument("Little Ramp heights must be in the range 0..4");
    for(const auto& [s,bank]:draft.banks){
        if(s<pieceCount||s>=bankKey||s==gridLead||!draft.layout.active(s))
            throw std::invalid_argument("Expected a custom road piece for banking");
        const auto last=lastPoint(s);
        for(unsigned p=0;p<=last;++p)
            if(bank[p]<-peakBank||bank[p]>peakBank||(p&&std::abs(bank[p]-bank[p-1])>bankStep))
                throw std::invalid_argument("Invalid bend banking");
        const auto before=draft.layout.previous(s),after=draft.layout.next(s);
        if((!draft.banks.count(before)&&bank[0])||
           bank[last]!=(draft.banks.count(after)?draft.banks.at(after)[0]:0))
            throw std::invalid_argument("Disconnected banking at a road join");
    }
    for(const auto& [key,value]:draft.points){
        const auto [segment,sample]=key;
        if((segment>=pieceCount&&!draft.layout.active(segment))||key!=pointKey(segment,sample,draft.layout)||value!=draft.clampOffset(segment,sample,value)||
           (!value&&(!sample||sample==lastPoint(segment))))
            throw std::invalid_argument("Invalid Little Ramp elevation point");
    }
    for(const auto& [key,value]:draft.samples){
        const auto [segment,sample]=key;
        if((segment>=pieceCount&&!draft.layout.active(segment))||!sample||sample>=lastPoint(segment)||draft.points.count(key)||value!=draft.clampOffset(segment,sample,value))
            throw std::invalid_argument("Invalid Little Ramp automatic sample");
    }
}
bool hasSamples(const LittleRampDraft& draft,unsigned segment){
    const auto it=draft.samples.lower_bound({segment,0});
    return it!=draft.samples.end()&&it->first.first==segment;
}
// A manual edit restores normal interpolation up to the next pin or join
// on either side. A shared end affects the two pieces that meet there.
void clearSpan(LittleRampDraft& draft,LittleRampDraft::Point key){
    if(draft.samples.empty())return;
    const auto clear=[&](unsigned s,unsigned p){
        draft.samples.erase({s,p});
        for(unsigned i=p;i>1&&!draft.pinned(s,i-1);--i)draft.samples.erase({s,i-1});
        for(unsigned i=p+1;i<lastPoint(s)&&!draft.pinned(s,i);++i)draft.samples.erase({s,i});
    };
    const auto [s,p]=key;
    clear(s,p);
    const auto previous=draft.layout.previous(s);
    if(!p&&elevationSegment(previous))clear(previous,lastPoint(previous));
}
bool centreOnly(const LittleRampDraft& draft,unsigned segment){
    const auto centre=centrePoint(segment);
    for(unsigned i=0;i<=lastPoint(segment);++i)
        if(i!=centre&&draft.pinned(segment,i))return false;
    return draft.pinned(segment,centre);
}

// Edit the supported Little Ramp record before native initialization. This
// lets the ordinary track parser build the grid, bases, lap distances, lane
// markings, obstacle tables and cache together, with one normal RNG pass.
void encodeLayout(NativeMemory& memory,const LittleRampLayout& layout){
    const LittleRampLayout base{layout.bottomUp,layout.rightIn};
    const auto begin=geometry::geometryAddress(geometry::readWord(memory,0x1f0a2));
    const auto end=geometry::geometryAddress(geometry::readWord(memory,0x1f0a4));
    if(end!=begin+124)throw std::runtime_error("Unexpected Little Ramp record size");
    std::vector<std::uint8_t> data(memory.begin()+begin,memory.begin()+end);
    // Offsets below are relative to the compressed track record, before
    // shortening the repeat runs or removing explicit diagonal pieces.
    if(data[0]!=pieceCount||data[9]!=0x9f||data[38]!=0x9f||data[16]||data[47]||
       data[65]!=0x2a||data[66]!=0x42||data[67]||data[116]!=2||data[117]!=2)
        throw std::runtime_error("Unexpected Little Ramp straight or feature data");
    data[0]=std::uint8_t(base.count());
    // Grid start, lap approach, finish marker, two obstacles and two recovery features.
    for(auto offset:{1,2,3,118,120,122,123})data[offset]=std::uint8_t(base.nativeIndex(data[offset]));
    // Packed coordinates increase by 16 going up and 1 going right.
    // Move the three bends with their straight lead-ins. Both diagonal
    // cuts are made at the bend end, leaving the ramp and landing fixed.
    const int up=int(layout.bottomUp),left=int(layout.rightIn),n=up+left;
    const auto shift=[&](unsigned offset,int delta){data[offset]=std::uint8_t(data[offset]+delta);};
    for(auto offset:{7,96,100,104,107,111})shift(offset,-17*left);
    for(auto offset:{20,24,28,32,36})shift(offset,16*up-left);
    for(auto offset:{49,51,55,58,62})shift(offset,17*up);
    for(auto repeat:{9,38})shift(repeat,-16*n);
    // Remove three-byte diagonal records and single-byte straight
    // profiles in reverse order so the earlier offsets stay valid.
    data.erase(data.begin()+95-3*left,data.begin()+95);
    data.erase(data.begin()+65,data.begin()+65+3*up);
    data.erase(data.begin()+48-n,data.begin()+48);
    data.erase(data.begin()+17-n,data.begin()+17);
    if(layout.road){
        // Retain the original runs byte for byte where possible. The grid
        // and jump delimit the two variable-length streams. A new piece
        // uses a shared flat profile until the elevation pass below.
        const auto& custom=*layout.road;
        const bool lower=!custom.codes[0].empty(),upper=!custom.codes[1].empty();
        const auto grid=std::uint8_t(layout.nativeIndex(upper?gridLead:15));
        std::vector<std::uint8_t> record{std::uint8_t(layout.count()),grid,grid,
            std::uint8_t(layout.nativeIndex(layout.next(36))),data[4],data[5]};
        const auto copy=[&](int first,int last){
            record.insert(record.end(),data.begin()+first,data.begin()+last);
        };
        const auto straight=[&](int column){
            record.insert(record.end(),{0xe0,std::uint8_t(16*up+column-left),0});
        };
        const auto lay=[&](const RoadPath& path){
            for(const auto& tile:path.tiles){
                const auto cell=tile.cell;
                record.insert(record.end(),{std::uint8_t(tile.properties),
                    std::uint8_t((15-cell.row)*16+cell.column),0});
            }
        };
        if(upper)straight(11);
        else{
            data[38-n]=0x1f; // End the original repeat at the grid lead-in.
            copy(6,40-n);
        }
        straight(10);
        const int jump=71-2*n-3*up,afterJump=jump+18;
        const int metadata=int(data.size())-12;
        if(lower)lay(custom.paths[0]);
        else{
            for(int x=9;x>=3+n;--x)straight(x);
            copy(48-2*n,jump);
        }
        copy(jump,afterJump);
        if(!upper){
            copy(afterJump,metadata+6);
            for(int i:{6,8,10,11}){
                record.push_back(std::uint8_t(layout.nativeIndex(base.pieceAt(data[metadata+i]))));
                if(i<10)record.push_back(data[metadata+i+1]);
            }
        }else{
            lay(custom.paths[1]);
            copy(metadata,metadata+4);
            const bool drop=custom.details&Drop;
            const auto count=std::uint8_t(drop?2:1);
            record.insert(record.end(),{count,count,std::uint8_t(layout.nativeIndex(takeoffSegment)),data[metadata+7]});
            if(drop){
                const auto first=layout.nativeIndex(custom.dropStart);
                record.insert(record.end(),{std::uint8_t(first+3),data[metadata+9],std::uint8_t(first+1)});
            }
            record.push_back(std::uint8_t(layout.nativeIndex(gapSegment)));
        }
        data=std::move(record);
    }
    // This Practice-only memory contains one playable circuit. A longer
    // stream can use the other track slots, up to the difficulty tables.
    if(begin+data.size()>trackBankEnd)throw std::runtime_error("Little Ramp record exceeds the track bank");
    std::copy(data.begin(),data.end(),memory.begin()+begin);
}

void shapeElevations(NativeMemory& memory,const LittleRampDraft& draft){
    auto track=state::memory::decodeTrackGeometry(memory);
    TrackProfileMask retained{};
    const auto layout=draft.layout;
    if(track.segmentCount!=layout.count())throw std::runtime_error("Unexpected Little Ramp layout");
    // Pack just this lap's profiles into the private copy of the native
    // profile bank. Keeping every unused stock profile in place leaves
    // insufficient contiguous space when all edges need 16-bit samples.
    // Leave profile zero (the gap) alone and defer writing the offset table
    // until all source profiles have been read from the original memory.
    constexpr unsigned origin=0x1ef82;
    unsigned cursor=profileStart(memory,1)-origin;
    // A banked high-precision lap can need two wide profiles per piece.
    // Once the grid and descriptors have been decoded, this private race
    // no longer reads the packed track records. Reuse that space on overflow.
    const auto end=profileStart(memory,0x77)-origin;
    const auto records=geometry::geometryAddress(geometry::readWord(memory,0x1f0a2))-origin;
    std::array<unsigned,128> starts{};
    unsigned nextSlot=1;
    // Left and right edges often have the same shape at different base
    // heights. Reuse identical samples to conserve the 7-bit profile IDs.
    std::map<std::vector<std::uint8_t>,unsigned> packed;
    const auto store=[&](const std::vector<std::uint8_t>& samples){
        if(!draft.banks.empty()){
            const auto match=packed.find(samples);
            if(match!=packed.end())return match->second;
        }
        const auto bytes=unsigned(samples.size());
        if(nextSlot==0x25)++nextSlot; // Special stock cache rule, retained explicitly below.
        if(cursor+bytes>end&&cursor<records)cursor=records;
        if(cursor+bytes>trackBankEnd-origin||nextSlot>=starts.size())throw std::runtime_error("Little Ramp profile bank is full");
        starts[nextSlot]=cursor;
        std::copy(samples.begin(),samples.end(),track.geometry.begin()+cursor);
        if(!draft.banks.empty())packed.emplace(samples,nextSlot);
        cursor+=bytes;
        return nextSlot++;
    };
    const auto apply=[&](unsigned piece,const std::vector<double>& delta){
        const auto segment=layout.nativeIndex(piece);
        const auto c=loadTrackSegmentConfiguration(track,std::uint8_t(segment));
        if((c.format&0x80)||(!delta.empty()&&c.mode+1u!=delta.size()))
            throw std::runtime_error("Unexpected Little Ramp edge geometry");
        if(c.format==0x25)retained[segment]|=1u<<6;
        const auto generated=draft.banks.find(piece);
        const bool shared=c.primaryOffset==c.alternateOffset&&piece<bankKey&&generated==draft.banks.end();
        if(delta.empty()){
            // Copy unedited samples, including all original visibility bits.
            const auto copy=[&](std::uint16_t offset){
                const auto first=memory.begin()+geometry::geometryAddress(offset);
                return store({first,first+c.mode+1});
            };
            const auto left=copy(c.primaryOffset);
            const auto right=shared?left:copy(c.alternateOffset);
            track.primaryGeometry[segment]=std::uint8_t(left);
            track.alternateGeometry[segment]=std::uint8_t(right|(track.alternateGeometry[segment]&0x80));
            return;
        }
        const auto edgeHeights=[&](unsigned offset){
            std::vector<int> heights;
            for(unsigned i=0;i<delta.size();++i)
                heights.push_back(32*compactHeight(memory.at(offset+i))+int(delta[i]*32));
            return heights;
        };
        auto primary=edgeHeights(geometry::geometryAddress(c.primaryOffset));
        auto alternate=edgeHeights(geometry::geometryAddress(c.alternateOffset));
        if(piece>=bankKey||generated!=draft.banks.end()){
            const auto& bank=piece>=bankKey?slotFor(piece).bank:generated->second;
            for(unsigned p=0;p<primary.size();++p){
                primary[p]+=32*bank[p];
                alternate[p]-=32*bank[p];
            }
        }
        const auto needsWords=[](const std::vector<int>& heights){
            const auto bounds=std::minmax_element(heights.begin(),heights.end());
            // A common fractional offset fits in the base. Only the
            // residuals must be integral steps to use a compact profile.
            return *bounds.second-*bounds.first>127*32||
                std::any_of(heights.begin(),heights.end(),[&](int h){return (h-*bounds.first)%32!=0;});
        };
        const bool wide=needsWords(primary)||needsWords(alternate);
        const auto bytes=unsigned(delta.size())*(wide?2:1);
        const auto writeEdge=[&](bool second,const std::vector<int>& heights,unsigned sharedSlot=0u){
            auto& id=(second?track.alternateGeometry:track.primaryGeometry)[segment];
            auto& base=(second?track.alternateBase:track.primaryBase)[segment];
            const auto old=profileStart(memory,id&0x7f);
            std::vector<std::uint8_t> samples;
            samples.reserve(bytes);
            const int floor=*std::min_element(heights.begin(),heights.end());
            for(unsigned i=0;i<heights.size();++i){
                const bool edge=(memory[old+i]&0x80)||(elevationSegment(piece)&&i>0&&i+1<heights.size());
                const int height=heights[i]-floor;
                const int absolute=base+heights[i];
                if(absolute<32*groundHeight||absolute>32*maximumHeight)
                    throw std::runtime_error("Little Ramp edge outside the driving height range");
                if(wide){
                    const unsigned word=(edge?0x8000u:0u)|unsigned(height);
                    samples.push_back(std::uint8_t(word>>8));
                    samples.push_back(std::uint8_t(word));
                }else samples.push_back(encodeSample(height/32,edge));
            }
            const unsigned slot=sharedSlot?sharedSlot:store(samples);
            id=std::uint8_t(slot|(second?(id&0x80):(wide?0x80:0)));
            base=std::uint16_t(base+floor);
            return slot;
        };
        const auto left=writeEdge(false,primary);
        writeEdge(true,alternate,shared?left:0u);
    };
    for(unsigned native=0;native<layout.count();++native){
        const auto segment=layout.pieceAt(native);
        if(!elevationSegment(segment))continue;
        const auto& slot=slotFor(segment);
        const auto last=slot.last;
        const auto index=layout.nativeIndex(segment);
        if(segment<bankKey&&!draft.banks.count(segment)){
            if(!draft.modified(segment)){apply(segment,{});continue;}
            // Only the original pieces have their cross slope in the source profiles.
            const auto config=loadTrackSegmentConfiguration(track,std::uint8_t(index));
            const auto left=geometry::geometryAddress(config.primaryOffset);
            const auto right=geometry::geometryAddress(config.alternateOffset);
            for(unsigned p=0;p<=last;++p){
                const auto a=track.primaryBase[index]+32*compactHeight(memory.at(left+p));
                const auto b=track.alternateBase[index]+32*compactHeight(memory.at(right+p));
                if(a!=32*(slot.centre[p]+slot.bank[p])||b!=32*(slot.centre[p]-slot.bank[p]))
                    throw std::runtime_error("Unexpected Little Ramp banking or height");
            }
        }
        const auto delta=draft.profile(segment);
        const bool shaped=hasSamples(draft,segment);
        const auto bank=draft.banks.find(segment);
        for(unsigned i=1;i<last;++i){
            // The far mesh must keep changes of roll on the approaches,
            // even when the centre line is perfectly straight.
            const bool roll=bank!=draft.banks.end()&&
                2*bank->second[i]!=bank->second[i-1]+bank->second[i+1];
            if(roll||shaped||draft.pinned(segment,i))retained[index]|=std::uint16_t(1u<<i);
        }
        if(last%2&&centreOnly(draft,segment))retained[index]|=std::uint16_t(1u<<(last/2));
        apply(segment,delta);
    }
    // Blend F9 and J5 into the solid parts of the ramps only. Keep both
    // lips, the gap samples and the existing ramp step controls independent.
    for(unsigned segment:{takeoffSegment,landingSegment}){
        const bool takeoff=segment==takeoffSegment;
        const auto change=takeoff?draft.height(segment-1,lastPoint(segment-1)):draft.height(segment+1,0);
        if(!change){apply(segment,{});continue;}
        std::vector<double> delta(12);
        if(takeoff){
            for(int i=0;i<7;++i)delta[i]=interpolate(change,0,i,7);
        }else{
            for(int i=1;i<=11;++i)delta[i]=interpolate(0,change,i-1,10);
        }
        apply(segment,delta);
    }
    state::memory::encodeTrackGeometry(memory,track);
    for(unsigned slot=1;slot<nextSlot;++slot)if(starts[slot]){
        const auto address=0xb100+starts[slot];
        geometry::writeWord(memory,0x1efa2+2*slot,std::uint16_t((address<<8)|(address>>8)));
    }
    rebuildNativeTrackGeometryCache(memory,retained);
}
}

bool elevationSegment(unsigned segment){
    return segment<bySegment.size()?bySegment[segment]!=nullptr:segment<roadKeyLimit;
}
int stockHeight(unsigned segment,unsigned sample){return slotFor(segment).centre.at(sample);}
std::pair<int,int> LittleRampDraft::centreLimits(unsigned segment,unsigned sample)const{
    const auto it=banks.find(segment);
    const auto bank=it==banks.end()?slotFor(segment).bank.at(sample):std::abs(it->second.at(sample));
    return {groundHeight+bank,maximumHeight-bank};
}
double LittleRampDraft::clampOffset(unsigned segment,unsigned sample,double offset)const{
    const auto [low,high]=centreLimits(segment,sample);
    const auto base=stockHeight(segment,sample);
    return std::clamp(quantize(offset),double(low-base),double(high-base));
}
unsigned lastPoint(unsigned segment){return slotFor(segment).last;}
unsigned centrePoint(unsigned segment){return (lastPoint(segment)+1)/2;}

bool LittleRampDraft::pinned(unsigned segment,unsigned sample)const{
    return points.count(pointKey(segment,sample,layout))!=0;
}
bool LittleRampDraft::modified(unsigned segment)const{
    if(segment==takeoffSegment)return takeoff!=0;
    if(segment==landingSegment)return landing!=0;
    if(hasSamples(*this,segment))return true;
    if(elevationSegment(segment))
        for(unsigned i=0;i<=lastPoint(segment);++i)if(pinned(segment,i))return true;
    return false;
}
namespace {
std::vector<double> interpolatedProfile(const LittleRampDraft& draft,unsigned segment,bool wholeUnits=false){
    const auto last=lastPoint(segment);
    std::vector<double> result(last+1);
    unsigned previous=0;
    for(unsigned i=0;i<=last;++i){
        const auto it=draft.points.find(pointKey(segment,i,draft.layout));
        if(it!=draft.points.end())result[i]=it->second;
        else if(i!=last)continue;
        for(unsigned k=previous+1;k<i;++k)
            result[k]=interpolate(result[previous],result[i],k-previous,i-previous,wholeUnits);
        previous=i;
    }
    // A lone centre handle keeps the rounded v2 hill or dip shape. Other
    // profiles interpolate between the authored points in driving order.
    if(centreOnly(draft,segment)){
        const auto rise=result[centrePoint(segment)];
        const int span=int(last/2)-1,denominator=span*span*span;
        for(unsigned i=0;i<=last;++i){
            const int t=std::max(0,int(std::min(i,last-i))-1);
            const int weight=t*t*(3*span-2*t);
            result[i]=quantize(rise*weight/denominator,wholeUnits);
        }
    }
    for(unsigned i=1;i<last;++i)result[i]=draft.clampOffset(segment,i,result[i]);
    return result;
}
}
std::vector<double> LittleRampDraft::profile(unsigned segment)const{
    auto result=interpolatedProfile(*this,segment);
    for(auto it=samples.lower_bound({segment,0});it!=samples.end()&&it->first.first==segment;++it)
        result.at(it->first.second)=it->second;
    return result;
}
double LittleRampDraft::height(unsigned segment,unsigned sample)const{
    if(segment==takeoffSegment)return takeoff;
    if(segment==landingSegment)return landing;
    return profile(segment).at(sample);
}
void LittleRampDraft::setHeight(unsigned segment,unsigned sample,double value){
    if(segment==takeoffSegment||segment==landingSegment){
        if(value<0||value>maximumRampSteps||value!=std::trunc(value))throw std::invalid_argument("Invalid ramp height");
        (segment==takeoffSegment?takeoff:landing)=int(value);
        return;
    }
    const auto key=pointKey(segment,sample,layout);
    if(value!=clampOffset(segment,sample,value))throw std::invalid_argument("Invalid road height");
    clearSpan(*this,key);
    if(!value){
        points.erase(key);
        if(!sample||sample==lastPoint(segment)||height(segment,sample)==0)return;
    }
    points[key]=value;
}
void LittleRampDraft::release(unsigned segment,unsigned sample){
    const auto key=pointKey(segment,sample,layout);
    if(points.erase(key))clearSpan(*this,key);
}
void LittleRampDraft::reset(unsigned segment){
    if(!elevationSegment(segment)){setHeight(segment,0,0);return;}
    for(unsigned i=0;i<=lastPoint(segment);++i){
        samples.erase({segment,i});
        release(segment,i);
    }
}
LittleRampDraft LittleRampDraft::forJumpTest()const{
    // Restore the grid piece just before the line through the join into
    // E10. Keep the rest of the edited lap available after the handoff.
    auto jump=*this;
    if(layout.road){
        // The recorded steering only knows the six corner layouts.
        restoreRoad(jump);
        jump.layout={layout.bottomUp,layout.rightIn};
    }
    for(unsigned i=15;i<jumpApproachSegment;i=jump.layout.next(i))jump.reset(i);
    return jump;
}

LittleRampDraft readLittleRampDraft(const std::filesystem::path& draft){
    std::ifstream in(draft);
    if(!in)throw std::runtime_error("Cannot open the Little Ramp draft file");
    const std::string prefix="little-ramp-v";
    std::string format;
    int version=0;
    if(in>>format){
        if(format==prefix+"13")version=13;
        else if(format==prefix+"12")version=12;
        else if(format==prefix+"11")version=11;
        else if(format==prefix+"10")version=10;
        else if(format.size()==prefix.size()+1&&format.find(prefix)==0&&format.back()>='1'&&format.back()<='9')
            version=format.back()-'0';
    }
    if(!version)throw std::runtime_error("Expected a Little Ramp v1 to v13 draft");
    LittleRampDraft result{readSteps(in,"crest-steps"),readSteps(in,"landing-steps")};
    std::string key;
    if(version==9){
        int row{};
        if(!(in>>key>>row)||key!="bottom-row"||row!=15)
            throw std::runtime_error("Expected bottom-row 15 in a Little Ramp v9 draft");
        result.layout={1,0};
    }else if(version>=10){
        int row{};
        char column{};
        if(!(in>>key>>row)||key!="bottom-row"||row<14||row>16||
           !(in>>key>>column)||key!="right-column"||column<'N'||column>'P')
            throw std::runtime_error("Expected bottom-row 14..16 and right-column N..P in a Little Ramp layout");
        result.layout={unsigned(16-row),unsigned('P'-column)};
        if(!result.layout.valid())throw std::runtime_error("Little Ramp corners are too close together");
    }
    if(version>=11){
        std::string lower,upper;
        if(!(in>>key>>lower)||key!="to-jump"||!(in>>key>>upper)||key!="to-grid")
            throw std::runtime_error("Expected to-jump and to-grid road directions");
        unsigned flags=0;
        if(version>=12&&(!(in>>key>>flags)||key!="road-details"||(!flags&&version==12)||
           (flags&~(lowerDetails|upperDetails))||
           ((flags&lowerDetails)&&!(flags&ShapedLower))||((flags&upperDetails)&&!(flags&ShapedUpper))))
            throw std::runtime_error("Invalid Little Ramp road details");
        result.layout=roadLayout(result.layout,lower,upper,flags);
        if(flags&&(!result.layout.road||result.layout.road->details!=flags))throw std::runtime_error("Road details do not match this route");
    }
    while(in>>key){
        int piece{},point{};
        double value{};
        if(!(in>>piece)||piece<1||(piece>int(pieceCount)&&!result.layout.active(piece-1))||!elevationSegment(piece-1)||version<firstDraftVersion(piece-1))
            throw std::runtime_error("Expected an editable piece number for this draft version");
        const auto segment=unsigned(piece-1);
        if(version==13&&key=="bank"){
            if(result.banks.count(segment))throw std::runtime_error("Duplicate Little Ramp bank");
            auto& bank=result.banks[segment];
            for(unsigned p=0;p<=lastPoint(segment);++p)
                if(!(in>>bank[p]))throw std::runtime_error("Incomplete Little Ramp bank");
            continue;
        }
        const bool automatic=version>=4&&key=="auto";
        if(version==2&&key=="straight"){
            if(!(in>>value)||value!=std::trunc(value)||!value||value < -maximumHillSteps||value>maximumHillSteps)
                throw std::runtime_error("Expected a nonzero straight height in -4..4");
            point=int(centrePoint(segment))+1;
            value*=hillStepHeight;
        }else if(version<3||
                 (!automatic&&key!="point")||!(in>>point>>value)||point<1||(version<6&&value!=std::trunc(value)))
            throw std::runtime_error("Invalid Little Ramp draft entry");
        auto& entries=automatic?result.samples:result.points;
        if(!entries.emplace(pointKey(segment,point-1,result.layout),value).second)
            throw std::runtime_error("Duplicate Little Ramp elevation point or join");
    }
    validate(result);
    // v4/v5 stored only deviations from a whole-unit profile. Mixing those
    // corrections with fractional neighbours can turn a climb into dips.
    // Recover the old automatic samples on shaped pieces, leaving them
    // unpinned so the next Smooth or Flatten can replace them in one go.
    if(version<6&&!result.samples.empty())for(const auto& slot:road){
        const auto s=slot.segment;
        if(!hasSamples(result,s))continue;
        const auto old=interpolatedProfile(result,s,true);
        const auto current=interpolatedProfile(result,s);
        for(unsigned p=1;p<slot.last;++p)
            if(old[p]!=current[p])result.samples.emplace(LittleRampDraft::Point{s,p},old[p]);
    }
    return result;
}

void saveLittleRampDraft(const std::filesystem::path& path,LittleRampDraft expected,LittleRampDraft draft){
    validate(draft);
    // Hold the transaction across the compare and atomic rename. Windows
    // removes this sidecar even if the editor exits in the middle of a save.
    const auto lockPath=runtime::windowsFilePath(path).wstring()+L".edit-lock";
    const auto handle=CreateFileW(lockPath.c_str(),GENERIC_WRITE|DELETE,0,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,nullptr);
    if(handle==INVALID_HANDLE_VALUE)throw std::runtime_error("Cannot lock the draft for saving. Check file access and retry.");
    const std::unique_ptr<void,decltype(&CloseHandle)> lock(handle,CloseHandle);
    if(!(readLittleRampDraft(path)==expected))
        throw std::runtime_error("The draft file changed. Choose Back and press R to reload it before editing.");
    const int version=draftVersion(draft);
    std::string text="little-ramp-v"+std::to_string(version)+"\n";
    text+="crest-steps "+std::to_string(draft.takeoff)+"\nlanding-steps "+std::to_string(draft.landing)+"\n";
    if(version>=9)text+="bottom-row "+std::to_string(16-draft.layout.bottomUp)+"\n";
    if(version>=10)text+="right-column "+std::string(1,char('P'-draft.layout.rightIn))+"\n";
    if(version>=11)text+="to-jump "+roadCodes(draft.layout,RoadRun::ToJump)+"\nto-grid "+roadCodes(draft.layout,RoadRun::ToGrid)+"\n";
    if(version>=12)text+="road-details "+std::to_string(draft.layout.road->details)+"\n";
    for(const auto& [s,bank]:draft.banks){
        text+="bank "+std::to_string(s+1);
        for(unsigned p=0;p<=lastPoint(s);++p)text+=" "+std::to_string(bank[p]);
        text+="\n";
    }
    for(const auto& [key,value]:draft.points){
        const auto [segment,sample]=version>=11?key:filePoint(key);
        if(version==2)text+="straight "+std::to_string(segment+1)+" "+std::to_string(int(value)/hillStepHeight)+"\n";
        else text+="point "+std::to_string(segment+1)+" "+std::to_string(sample+1)+" "+heightText(value)+"\n";
    }
    for(const auto& [key,value]:draft.samples)
        text+="auto "+std::to_string(key.first+1)+" "+std::to_string(key.second+1)+" "+heightText(value)+"\n";
    std::string error;
    if(!runtime::career_files::atomicWrite(std::filesystem::absolute(path),{text.begin(),text.end()},error))
        throw std::runtime_error(error);
}

static runtime::NativeStartupData prepareLittleRamp(const std::filesystem::path& pack,const LittleRampDraft& draft){
    validate(draft);
    auto data=runtime::startNativeGame(pack);
    const auto crest=profileStart(*data.memory,0x29);
    const auto landing=profileStart(*data.memory,0x2a);
    for(unsigned section=1;section<=7;++section)
        raiseSample(*data.memory,crest,section,int(section)*draft.takeoff);
    for(unsigned section=1;section<=10;++section)
        raiseSample(*data.memory,landing,section,int(11-section)*draft.landing);
    if(draft.layout.moved())encodeLayout(*data.memory,draft.layout);
    initializeNativeTrack(*data.memory,0);
    if(!draft.points.empty()||!draft.samples.empty()||!draft.banks.empty()||(draft.layout.road&&draft.layout.road->details))
        shapeElevations(*data.memory,draft);
    return data;
}
runtime::NativeStartupData buildLittleRampDraft(const std::filesystem::path& pack,const LittleRampDraft& draft,
                                               runtime::NativeTrackPreview* preview){
    auto data=prepareLittleRamp(pack,draft);
    // As in the Practice menu, render before car placement. The overview
    // retains the low position bits, so a grid start would skip column A.
    if(preview)preview->load(*data.memory);
    runtime::initializeNativeRace(*data.memory,draft.profileMode());
    return data;
}
runtime::NativeStartupData loadLittleRampDraft(const std::filesystem::path& pack,const std::filesystem::path& path){
    return buildLittleRampDraft(pack,readLittleRampDraft(path));
}

namespace {
constexpr unsigned throttle=1;
// Keep the car on the approach piece until handoff. The initial crane
// drop and the acceleration needed to roll vary with the edited grade.
unsigned rollingTicks(const runtime::NativeStartupData& race,TrackProfileMode mode,unsigned segment,unsigned speed){
    auto trial=std::make_unique<runtime::RaceScene>();
    trial->loadNativeState(*race.memory,race.payload,{},mode);
    unsigned best=0;
    for(unsigned tick=0;tick<180;++tick){
        if(!trial->stepLive(throttle)||trial->liveTerminal())break;
        const auto& frame=trial->frames().back();
        const auto& progress=frame.nearInputs.progress;
        if(frame.restarts||frame.damage||progress.playerSegment!=segment)break;
        if(frame.nearInputs.drawing.raceStartTimer||(progress.offTrackFlags&0x80)||progress.offRoadSide||
           !frame.pose.averageWheelVelocity||frame.forwardSpeed<0x900||frame.forwardSpeed>=0x8000)continue;
        best=trial->liveTicks();
        if(frame.forwardSpeed>=speed)break;
    }
    return best;
}
}
SectionStart prepareSectionStart(const std::filesystem::path& pack,const LittleRampDraft& draft,
                                 const ElevationStretch& stretch){
    const auto& layout=draft.layout;
    const auto first=stretch.first();
    if(!layout.active(first)||first==gapSegment)throw std::invalid_argument("Select a road section first.");
    auto track=prepareLittleRamp(pack,draft);
    const auto restart=state::restart::readData(*track.memory);
    const auto mode=draft.profileMode();
    // Aim two pieces upstream in lap order, even for reversed selections.
    // Prefer a shorter run-up to backing through a string of tight bends.
    // Stay on this side of the jump except when testing the jump itself.
    const auto entry=layout.nativeIndex(first);
    const auto available=first==landingSegment?layout.count()-1:
        (entry+layout.count()-layout.nativeIndex(landingSegment))%layout.count();
    for(unsigned i=1;i<=available;++i){
        const auto distance=available>1&&i<=2?3-i:i;
        const auto segment=(entry+layout.count()-distance)%layout.count();
        const auto piece=layout.pieceAt(segment);
        if(stretch.contains(piece)||piece==takeoffSegment||piece==gapSegment)continue;
        RaceRestartState placement{};
        preparePlayerRestart(restart,std::uint8_t(segment),placement);
        if(placement.playerSegment!=segment)continue;
        // Override only the initial spawn. Leave the lap gate and normal
        // crane recovery on the actual edited circuit.
        auto memory=std::make_unique<runtime::NativeMemory>(*track.memory);
        (*memory)[0x1ca1b]=std::uint8_t(segment);
        runtime::initializeNativeRace(*memory,mode);
        track.memory.swap(memory);
        const auto ticks=rollingTicks(track,mode,segment,distance==1?0xc00:0x1000);
        if(ticks)return {std::move(track),mode,ticks};
        track.memory.swap(memory);
    }
    throw std::runtime_error("No safe rolling start before this section. Try a different start or use Test Drive.");
}
void SectionStart::load(runtime::RaceScene& scene,const std::filesystem::path& recordings)const{
    scene.loadNativeState(*race.memory,race.payload,recordings,mode);
    for(unsigned tick=0;tick<ticks;++tick)
        if(!scene.stepLive(throttle)||scene.liveTerminal())
            throw std::runtime_error("The section approach ended before the rolling start.");
}

LittleRampMap::LittleRampMap(const runtime::NativeMemory& memory,LittleRampLayout source):layout(source){
    const auto data=state::trackProgress::readData(memory);
    if(!layout.road){
        if(data.track.segmentCount>pieceCount)throw std::runtime_error("Missing custom road layout");
        const auto n=(pieceCount-data.track.segmentCount)/3;
        const unsigned left=15-data.segmentCoordinates[0]%16;
        layout={n-left,left};
    }
    if(!layout.valid()||data.track.segmentCount!=layout.count())throw std::runtime_error("Invalid Little Ramp piece count");
    startLine=layout.pieceAt(memory[0x1ca32]);
    pieces.resize(layout.road?roadKeyLimit:pieceCount);
    // A centred, unrotated view keeps all grid coordinates in the signed
    // camera range. Detailed strips include pieces omitted by the far mesh.
    TrackProgressState camera{};
    camera.viewX=8;camera.viewZ=8;
    for(unsigned i=0;i<data.track.segmentCount;++i){
        const int cell=data.segmentCoordinates[i];
        const auto config=loadTrackSegmentConfiguration(data.track,std::uint8_t(i));
        MapPiece piece{cell%16,15-cell/16,(config.steeringFlags&0x80)!=0,false,{},{}};
        const auto strips=buildDetailedTrackDepth(data,camera,std::uint8_t(i));
        if(strips.empty())throw std::runtime_error("Missing Little Ramp map geometry");
        const auto append=[&](const RenderCameraRelative& left,const RenderCameraRelative& right){
            // One cell spans 128 world units. The renderer halves vertical distances.
            piece.samples.push_back({8+(left.side+right.side)/256,8-(left.forward+right.forward)/256,
                                     -(left.down+right.down)});
            if(left.down!=right.down)piece.banked=true;
        };
        append(strips.front()[0],strips.front()[1]);
        for(const auto& strip:strips)append(strip[3],strip[2]);
        // Keep the logical jump cells clickable across the gap, but display
        // only solid road in the profile, ending and starting at the two lips.
        const auto id=layout.pieceAt(i);
        if(id!=gapSegment){
            const unsigned first=id==landingSegment?1:0;
            const unsigned last=id==takeoffSegment?7:config.mode;
            for(unsigned section=first;section<=last;++section)
                piece.profile.push_back(piece.samples.at(section).elevation);
        }
        pieces[id]=std::move(piece);
    }
}

std::optional<unsigned> LittleRampMap::at(int column,int row)const{
    for(unsigned n=0;n<layout.count();++n){
        const auto i=layout.pieceAt(n);
        if(pieces[i].column==column&&pieces[i].row==row)return i;
    }
    return std::nullopt;
}

bool MapPiece::profileReversed()const{
    const auto& entry=samples.front();
    const auto& exit=samples.back();
    return vertical()?entry.y>exit.y:entry.x>exit.x;
}
unsigned MapPiece::graphIndex(unsigned index)const{
    return profileReversed()?unsigned(profile.size()-1)-index:index;
}
std::array<ProfileEnd,2> LittleRampMap::profileEnds(unsigned segment)const{
    const auto& piece=pieces.at(segment);
    const auto previous=layout.previous(segment),next=layout.next(segment);
    // The gap has no road surface. Its two labels describe the separate lips.
    const bool gap=segment==gapSegment;
    ProfileEnd entry{previous,gap?pieces[previous].profile.back():piece.profile.front()};
    ProfileEnd exit{next,gap?pieces[next].profile.front():piece.profile.back()};
    if(piece.profileReversed())std::swap(entry,exit);
    return {entry,exit};
}

bool ElevationStretch::extend(unsigned segment){
    if(!layout_.active(segment)||!elevationSegment(anchor_)||!elevationSegment(segment))return false;
    tip_=segment;
    return true;
}
bool ElevationStretch::modified(const LittleRampDraft& draft)const{
    for(unsigned i=0;i<size();++i)if(draft.modified(pieceAt(i)))return true;
    return false;
}
bool ElevationStretch::hasPins(const LittleRampDraft& draft)const{
    if(!elevationSegment(first()))return false;
    for(const auto& [point,value]:draft.points)
        if(contains(point.first)&&point.second&&point.second<lastPoint(point.first))return true;
    return false;
}
void ElevationStretch::unpinAll(LittleRampDraft& draft)const{
    if(!elevationSegment(first()))return;
    for(unsigned i=0;i<size();++i){
        const auto s=pieceAt(i);
        for(unsigned p=1;p<lastPoint(s);++p)draft.release(s,p);
    }
}
void ElevationStretch::reset(LittleRampDraft& draft)const{
    for(unsigned i=0;i<size();++i)draft.reset(pieceAt(i));
}
namespace {
struct Knot {int x;double y,slope{};};

// Monotone cubic Hermite interpolation. Use a shared tangent through
// climbs, and ease to horizontal at the ends, peaks and valleys. The
// weighted harmonic mean handles uneven spacing without overshooting.
std::vector<double> smoothHeights(std::vector<Knot> knots){
    for(std::size_t i=1;i+1<knots.size();++i){
        auto& k=knots[i];
        const double left=k.x-knots[i-1].x,right=knots[i+1].x-k.x;
        const double a=(k.y-knots[i-1].y)/left,b=(knots[i+1].y-k.y)/right;
        if(a*b>0)k.slope=3*(left+right)/((left+2*right)/a+(2*left+right)/b);
    }
    std::vector<double> values(knots.back().x+1);
    for(std::size_t i=1;i<knots.size();++i){
        const auto& a=knots[i-1];
        const auto& b=knots[i];
        const double length=b.x-a.x;
        for(int x=a.x;x<=b.x;++x){
            const double t=(x-a.x)/length;
            const double rise=(b.y-a.y)*t*t*(3-2*t);
            const double tangent=length*t*(1-t)*((1-t)*a.slope-t*b.slope);
            values[x]=quantize(a.y+rise+tangent);
        }
    }
    return values;
}
bool replaceSamples(LittleRampDraft& draft,unsigned segment,const std::vector<double>& values,unsigned offset=0){
    const auto last=lastPoint(segment);
    bool limited=false;
    for(unsigned p=1;p<last;++p)draft.samples.erase({segment,p});
    const auto ordinary=draft.profile(segment);
    for(unsigned p=1;p<last;++p){
        const auto target=values.at(offset+p);
        const auto value=draft.clampOffset(segment,p,target);
        if(value!=target)limited=true;
        if(!draft.pinned(segment,p)&&value!=ordinary[p])draft.samples[{segment,p}]=value;
    }
    return limited;
}
bool applyHeights(const ElevationStretch& stretch,LittleRampDraft& draft,std::vector<double> values){
    // Fit in absolute road heights, then store deltas from each stock
    // sample. Otherwise the original descent gets added to the new grade.
    unsigned offset=0;
    bool limited=false;
    for(unsigned i=0;i<stretch.size();++i){
        const auto s=stretch.pieceAt(i);
        const auto& slot=slotFor(s);
        for(unsigned p=0;p<slot.last;++p)values.at(offset+p)-=slot.centre[p];
        // Set each shared join once, before fitting the interiors.
        if(i){
            const auto target=values.at(offset);
            const auto value=draft.clampOffset(s,0,target);
            if(value!=target)limited=true;
            draft.setHeight(s,0,value);
        }
        offset+=slot.last;
    }
    offset=0;
    for(unsigned i=0;i<stretch.size();++i){
        const auto s=stretch.pieceAt(i);
        if(replaceSamples(draft,s,values,offset))limited=true;
        offset+=lastPoint(s);
    }
    return limited;
}
}
LittleRampDraft moveRoad(const LittleRampDraft& source,const LittleRampMap& map,const RoadMove& move){
    if(!source.layout.road&&!move.layout.road){
        auto draft=source;
        draft.layout=move.layout;
        return draft;
    }
    const auto run=move.run;
    auto draft=prepareRoad(source,run,move.layout);
    const auto& layout=draft.layout;
    if(!layout.road||layout.road->codes[unsigned(run)].empty())return draft;

    // Keep the centre heights of the moved pieces and the unchanged road
    // on either side. Only the new connectors need a fresh gradient.
    const bool lower=run==RoadRun::ToJump;
    const auto& path=layout.road->paths[unsigned(run)];
    const auto old=traceRoad(source.layout,run,roadCodes(source.layout,run));
    ElevationStretch span(layout.next(lower?16:36),layout),moved(move.first,layout);
    span.extend(layout.previous(lower?31:16));
    moved.extend(move.last);
    std::vector<double> heights(span.lastIndex()+1,-1);
    unsigned base=0;
    for(unsigned i=0;i<span.size();++i){
        const auto s=span.pieceAt(i),last=lastPoint(s);
        std::optional<unsigned> previous;
        if(s==gridLead)previous=source.layout.previous(16);
        else{
            const auto& t=path.tiles[i];
            if(moved.contains(s))previous=map.at(t.cell.column-move.offset.column,t.cell.row-move.offset.row);
            else if(std::any_of(old.tiles.begin(),old.tiles.end(),[&](auto p){
                return p.cell==t.cell&&p.properties==t.properties;
            }))previous=map.at(t.cell.column,t.cell.row);
        }
        if(previous){
            const auto& profile=map.pieces[*previous].profile;
            const auto end=unsigned(profile.size()-1);
            for(unsigned p=0;p<=last;++p){
                const auto k=p*end/last,remainder=p*end%last;
                const auto value=remainder?interpolate(profile[k],profile[k+1],remainder,last):profile[k];
                if(heights[base+p]<0||moved.contains(s))heights[base+p]=value;
                if(p&&p<last&&!remainder&&source.pinned(*previous,k))
                    draft.points[{s,p}]=value-stockHeight(s,p);
            }
        }
        base+=last;
    }
    heights.front()=map.pieces[lower?16:36].profile.back();
    heights.back()=map.pieces[lower?31:16].profile.front();
    unsigned prev=0;
    for(unsigned i=1;i<heights.size();++i)if(heights[i]>=0){
        for(unsigned p=prev+1;p<i;++p)heights[p]=interpolate(heights[prev],heights[i],p-prev,i-prev);
        prev=i;
    }
    applyHeights(span,draft,std::move(heights));
    return draft;
}

LittleRampDraft reshapeStretch(const LittleRampDraft& source,const LittleRampMap& map,const ElevationStretch& stretch,
                               const RoadMove& move,std::optional<unsigned> grip,const std::vector<GridCell>& controls){
    ElevationStretch changed(move.first,move.layout);
    changed.extend(move.last);
    auto draft=prepareRoad(source,move.run,move.layout,&changed);
    const bool lower=move.run==RoadRun::ToJump;
    const auto entry=lower?16u:36u,exit=lower?31u:16u;
    const auto& layout=draft.layout;
    const auto& path=layout.road->paths[unsigned(move.run)];
    const auto old=traceRoad(source.layout,move.run,roadCodes(source.layout,move.run));
    std::optional<GridCell> target;
    if(grip){
        const auto& handle=map.pieces[*grip];
        target=GridCell{handle.column+move.offset.column,handle.row+move.offset.row};
    }
    const auto& before=old.tiles;
    const auto& after=path.tiles;
    const auto same=[](const RoadTile& a,const RoadTile& b){
        return a.cell==b.cell&&a.properties==b.properties;
    };
    // Keep every sample on the common prefix and suffix. Resample just
    // the changed road. Split the grade at the grip and each held point
    // so a longer bend cannot slide a hill away from its control.
    unsigned left=0,right=0;
    const auto common=std::min(before.size(),after.size());
    while(left<common&&same(before[left],after[left]))++left;
    while(right+left<common&&same(before[before.size()-1-right],after[after.size()-1-right]))++right;
    ElevationStretch span(layout.next(entry),layout);
    span.extend(layout.previous(exit));
    std::vector<double> heights;
    const auto appendPiece=[&](unsigned previous,unsigned s){
        const auto& profile=map.pieces[previous].profile;
        for(unsigned p=0;p<lastPoint(s);++p){
            heights.push_back(profile[p]);
            if(p&&source.pinned(previous,p))draft.points[{s,p}]=draft.clampOffset(s,p,profile[p]-stockHeight(s,p));
        }
    };
    std::vector<double> samples;
    struct Anchor {GridCell cell;unsigned sample;};
    std::vector<Anchor> anchors;
    for(unsigned i=left;i<before.size()-right;++i){
        const auto c=before[i].cell;
        const auto s=map.at(c.column,c.row).value();
        if(!stretch.contains(s))throw std::logic_error("Road changed outside the selected stretch");
        const auto& profile=map.pieces[s].profile;
        if(s==grip||std::find(controls.begin(),controls.end(),c)!=controls.end())
            anchors.push_back({s==grip?*target:c,unsigned(samples.size())+centrePoint(s)});
        samples.insert(samples.end(),profile.begin(),profile.end()-1);
        if(i+1==before.size()-right)samples.push_back(profile.back());
    }
    if(samples.empty()||left+right>=after.size())throw std::logic_error("No road to reshape");
    for(unsigned i=0;i<left;++i){
        const auto c=after[i].cell;
        appendPiece(map.at(c.column,c.row).value(),after[i].id);
    }
    unsigned sourceAt=0,destAt=0,length=0;
    const auto fitTo=[&](unsigned sourceEnd,unsigned destEnd){
        const auto count=destEnd-destAt;
        for(unsigned p=0;p<count;++p){
            const auto scaled=p*(sourceEnd-sourceAt);
            const auto k=sourceAt+scaled/count;
            heights.push_back(interpolate(samples[k],samples[k+1],scaled%count,count));
        }
        sourceAt=sourceEnd;
        destAt=destEnd;
    };
    auto anchor=anchors.begin();
    for(unsigned i=left;i<after.size()-right;++i){
        if(anchor!=anchors.end()&&anchor->cell==after[i].cell){
            fitTo(anchor->sample,length+centrePoint(after[i].id));
            ++anchor;
        }
        length+=lastPoint(after[i].id);
    }
    if(anchor!=anchors.end())throw std::logic_error("Road lost a control point");
    fitTo(unsigned(samples.size()-1),length);
    for(unsigned i=unsigned(after.size())-right;i<after.size();++i){
        const auto c=after[i].cell;
        appendPiece(map.at(c.column,c.row).value(),after[i].id);
    }
    if(!lower)appendPiece(source.layout.previous(16),gridLead);
    heights.push_back(map.pieces[exit].profile.front());
    applyHeights(span,draft,std::move(heights));
    return draft;
}

void ElevationStretch::smooth(LittleRampDraft& draft)const{
    if(!elevationSegment(first()))return;
    const auto length=lastIndex();
    const bool useJoins=!hasPins(draft);
    const auto centre=[&](unsigned s,unsigned p){return stockHeight(s,p)+draft.height(s,p);};
    std::vector<Knot> knots{{0,centre(first(),0)}};
    for(unsigned i=1;i<length;++i){
        const auto [s,p]=atDistance(i);
        // Keep a hill built entirely from joins when there are no orange pins.
        if(p==0?useJoins:draft.pinned(s,p))knots.push_back({int(i),centre(s,p)});
    }
    knots.push_back({int(length),centre(last(),lastPoint(last()))});
    applyHeights(*this,draft,smoothHeights(std::move(knots)));
}
void ElevationStretch::flatten(LittleRampDraft& draft)const{
    if(!elevationSegment(first()))return;
    const auto finish=lastPoint(last());
    applyGradient(draft,stockHeight(first(),0)+draft.height(first(),0),
                  stockHeight(last(),finish)+draft.height(last(),finish),Gradient::Constant);
}
bool ElevationStretch::applyGradient(LittleRampDraft& draft,double start,double end,Gradient mode)const{
    const auto finish=lastPoint(last());
    const auto a=start-stockHeight(first(),0),b=end-stockHeight(last(),finish);
    if(a!=draft.clampOffset(first(),0,a)||b!=draft.clampOffset(last(),finish,b))
        throw std::invalid_argument("Invalid gradient endpoint");
    const int length=int(lastIndex());
    // Fit just the two ends, so an old crest or a join cannot kink the new slope.
    std::vector<double> values;
    if(mode==Gradient::Smooth)values=smoothHeights({{0,start},{length,end}});
    else for(int i=0;i<=length;++i)values.push_back(interpolate(start,end,i,length));
    // Rewriting an unchanged shared endpoint would discard automatic
    // samples on the neighbouring piece outside the selection.
    if(a!=draft.height(first(),0))draft.setHeight(first(),0,a);
    if(b!=draft.height(last(),finish))draft.setHeight(last(),finish,b);
    unpinAll(draft);
    return applyHeights(*this,draft,std::move(values));
}
void ElevationStretch::shape(LittleRampDraft& draft,unsigned segment,unsigned point,double height)const{
    // Shift-drag moves the existing shape, tapering the adjustment to zero
    // at the outer ends. Leave automatic samples free to follow their slope.
    const auto focus=distanceTo(segment)+point;
    const auto length=lastIndex();
    const auto delta=height-draft.height(segment,point);
    if(!delta)return;
    const auto adjustment=[&](unsigned i){
        if(i==focus)return delta;
        return i<focus?interpolate(0,delta,i,focus):interpolate(delta,0,i-focus,length-focus);
    };
    // Carry previously sculpted curves along with a Shift-drag.
    std::map<unsigned,std::vector<double>> curves;
    for(unsigned i=0;i<size();++i){
        const auto s=pieceAt(i);
        if(!hasSamples(draft,s))continue;
        auto& values=curves[s];
        values=draft.profile(s);
        const auto offset=distanceTo(s);
        for(unsigned p=1;p<lastPoint(s);++p)
            values[p]=draft.clampOffset(s,p,values[p]+adjustment(offset+p));
    }
    for(unsigned i=1;i<length;++i){
        const auto [s,p]=atDistance(i);
        if(i==focus||(p&&!draft.pinned(s,p)))continue;
        const auto amount=adjustment(i);
        if(!amount)continue;
        const auto value=draft.clampOffset(s,p,draft.height(s,p)+amount);
        // A pin moved to zero must stay fixed while the next join moves.
        if(p)draft.points.at({s,p})=value;
        else draft.setHeight(s,p,value);
    }
    draft.setHeight(segment,point,height);
    for(const auto& [s,values]:curves)replaceSamples(draft,s,values);
}
unsigned ElevationStretch::distanceTo(unsigned segment)const{
    if(!contains(segment))throw std::out_of_range("Piece outside the elevation stretch");
    unsigned index=0;
    for(unsigned i=0;i<order(segment)-order(first());++i)index+=lastPoint(pieceAt(i));
    return index;
}
LittleRampDraft::Point ElevationStretch::atDistance(unsigned distance)const{
    // Joins belong to the following piece. The final handle stays in the selection.
    for(unsigned i=0;i<size();++i){
        const auto s=pieceAt(i);
        const auto length=lastPoint(s);
        if(distance<length||(s==last()&&distance==length))return {s,distance};
        distance-=length;
    }
    throw std::out_of_range("Point outside the elevation stretch");
}
bool ElevationStretch::reversed(const LittleRampMap& map)const{
    // Extending around a bend or moving the active point must not mirror the graph.
    return map.pieces.at(anchor_).profileReversed();
}
std::array<ProfileEnd,2> ElevationStretch::profileEnds(const LittleRampMap& map)const{
    if(size()==1)return map.profileEnds(first());
    ProfileEnd entry{layout_.previous(first()),map.pieces[first()].profile.front()};
    ProfileEnd exit{layout_.next(last()),map.pieces[last()].profile.back()};
    if(reversed(map))std::swap(entry,exit);
    return {entry,exit};
}
unsigned ElevationStretch::segmentAt(const LittleRampMap& map,unsigned column)const{
    return pieceAt(reversed(map)?size()-1-column:column);
}
LittleRampDraft::Point ElevationStretch::pointAt(const LittleRampMap& map,unsigned index)const{
    return atDistance(reversed(map)?lastIndex()-index:index);
}
unsigned ElevationStretch::indexOf(const LittleRampMap& map,unsigned segment,unsigned point)const{
    const auto distance=distanceTo(segment)+point;
    return reversed(map)?lastIndex()-distance:distance;
}
} // namespace scr::replay
