#pragma once
#include "menus/multiplayer_menu.h"
#include "race/linked_race.h"

namespace scr::runtime {
// Each command is a single press from one seat, for the currently displayed
// revision. Both peers apply the commands in the same order.
enum class LanCommand : std::uint32_t {idle,up,down,left,right,select,back,preset,ready,withdraw};

class LanSetup {
public:
    static bool validName(const std::string&);
    const MultiplayerMenu& menu()const noexcept{return menu_;}
    const std::string& name(unsigned seat)const{return names_.at(seat);}
    const auto& totals()const noexcept{return totals_;}
    std::uint32_t revision()const noexcept{return revision_;}
    bool reviewing()const noexcept{return grid_.has_value();}
    bool ready(unsigned seat)const{return ready_.at(seat);}
    bool started()const noexcept{return started_;}
    bool allows(unsigned seat,LanCommand)const;
    NativeMenuImage image(const NativeMemory&,unsigned local)const;
private:
    friend class LanSession;
    MultiplayerMenu menu_;
    std::array<std::string,2> names_;
    std::array<std::uint32_t,2> totals_{};
    std::array<bool,2> ready_{};
    std::uint32_t revision_{1},round_{},seed_{};
    std::optional<LinkedDigest> grid_;
    bool started_{};
    bool apply(const NativeMemory&,const std::array<LanCommand,2>&);
    std::vector<std::uint8_t> snapshot()const;
};
} // namespace scr::runtime
