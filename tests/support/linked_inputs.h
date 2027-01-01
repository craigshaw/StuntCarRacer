#pragma once
#include "race/linked_race.h"
#include <fstream>
#include <stdexcept>
#include <string>

namespace scr::test {
using LinkedInputs=std::array<runtime::LinkedInput,2>;
inline std::vector<LinkedInputs> readLinkedInputs(const char* path,unsigned count) {
    std::ifstream file(path);
    std::string header;
    if(!std::getline(file,header)||header!="exchange,first,second")
        throw std::runtime_error("Missing linked driving inputs");
    std::vector<LinkedInputs> rows;
    unsigned index,a,b;
    char comma1,comma2;
    while(file>>index>>comma1>>a>>comma2>>b) {
        if(index!=rows.size()||comma1!=','||comma2!=','||a>31||b>31)
            throw std::runtime_error("Invalid linked input row");
        rows.push_back({{{a},{b}}});
    }
    if(!file.eof()||rows.size()!=count)throw std::runtime_error("Incomplete linked race");
    return rows;
}
} // namespace scr::test
