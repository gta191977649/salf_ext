#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <vector>
#include <memory>
#include <string>
#include <map>
#include <set>
#include <iomanip>
#include <utility>
namespace stories
{
    using u32 = uint32_t;
    using i32 = int32_t;
    using u8 = uint8_t;
    using Bytes = std::vector<u8>;
    namespace fs = std::filesystem;
    void Require(bool ok, const std::string& msg);
    std::string Hash256(const Bytes& bytes);

} // namespace stories
