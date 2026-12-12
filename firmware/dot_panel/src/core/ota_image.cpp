#include "ota_image.h"

#include <string.h>

namespace ota {

bool looksLikeAppImage(const uint8_t* b, size_t n) {
  if (b == nullptr || n < 0x24) return false;
  return b[0] == 0xE9 && b[0x20] == 0x32 && b[0x21] == 0x54 && b[0x22] == 0xCD && b[0x23] == 0xAB;
}

bool TagScanner::begin(const char* tag) {
  len_ = tag ? strlen(tag) : 0;
  k_ = 0;
  found_ = false;
  if (len_ == 0 || len_ > MAX_TAG) { len_ = 0; return false; }
  memcpy(tag_, tag, len_);
  // tabla de fallos de KMP
  fail_[0] = 0;
  size_t k = 0;
  for (size_t i = 1; i < len_; i++) {
    while (k > 0 && tag_[i] != tag_[k]) k = fail_[k - 1];
    if (tag_[i] == tag_[k]) k++;
    fail_[i] = (uint8_t)k;
  }
  return true;
}

void TagScanner::feed(const uint8_t* d, size_t n) {
  if (found_ || len_ == 0 || d == nullptr) return;
  for (size_t i = 0; i < n; i++) {
    const char c = (char)d[i];
    while (k_ > 0 && c != tag_[k_]) k_ = fail_[k_ - 1];
    if (c == tag_[k_]) k_++;
    if (k_ == len_) { found_ = true; return; }
  }
}

}  // namespace ota
