// msys2/cygwin hosts only: toml++ treats __CYGWIN__ as Windows and opens files through wide-character paths, which
// this libstdc++ does not have. The standard headers are pulled in first, with __CYGWIN__ intact, then toml++ is
// read as on any other POSIX host.
#pragma once
#include <algorithm>
#include <cfloat>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <iomanip>
#include <iosfwd>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>
#pragma push_macro("__CYGWIN__")
#undef __CYGWIN__
#include_next <toml++/toml.hpp>
#pragma pop_macro("__CYGWIN__")
