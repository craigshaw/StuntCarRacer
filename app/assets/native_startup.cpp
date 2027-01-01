#include "assets/native_startup.h"
#include "assets/local_asset_pack.h"
#include "supported_adf_sources.h"
#include "race/native_race_initialization.h"
#include "track/track_initialization.h"
#include "state/draw_bridge_adapter.h"
#include <algorithm>
#include <stdexcept>

namespace scr::runtime {
std::unique_ptr<NativeMemory> freshGameMemory(const std::vector<std::uint8_t>& payload){
    auto memory=std::make_unique<NativeMemory>();
    if(payload.size()!=detail::payload_bytes)throw std::invalid_argument("Unexpected game payload length");
    std::copy(payload.begin(),payload.end(),memory->begin()+detail::load_address);
    initializeNativeAssets(*memory);
    initializeNativeLoadState(*memory);
    initializeNativeGameData(*memory);
    return memory;
}
NativeStartupData startNativeGame(const std::filesystem::path& pack){
    auto assets=loadLocalAssetPack(pack);
    return {freshGameMemory(assets.payload),std::move(assets.payload)};
}
void initializeNativePractice(NativeMemory& memory,unsigned trackId){
    initializeNativeTrack(memory,trackId);
    if(state::drawBridge::animate(memory).geometryUpdated)rebuildNativeTrackGeometryCache(memory);
    initializeNativeRace(memory);
}
NativeStartupData startNativeRace(const std::filesystem::path& pack,unsigned trackId){
    if(trackId>=8)throw std::invalid_argument("Native track ID must be0..7");
    auto data=startNativeGame(pack);
    initializeNativePractice(*data.memory,trackId);
    return data;
}
} // namespace scr::runtime
