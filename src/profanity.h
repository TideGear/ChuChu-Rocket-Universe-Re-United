// Wraps Re-Nyastered's LDNOOBW-based NameFilter (CC BY 4.0) for player names and generated lobby codes.
#pragma once
#include "net_words.hpp"
#include <string>

inline bool profanity_contains(const std::string& raw) {
  static const ccr::net::NameFilter kFilter;
  return !raw.empty() && kFilter.bad(raw);
}
