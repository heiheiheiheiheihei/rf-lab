// The main loop owns the BLE byte queue. Typical state/event traffic fits in
// the inline ring. A tools page can borrow another 6 KiB until the queue drains.
#pragma once
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

namespace divble {

class TxQueue {
 public:
  static constexpr size_t kInline = 2048;
  static constexpr size_t kMax = 8192;

  TxQueue() = default;
  TxQueue(const TxQueue&) = delete;
  TxQueue& operator=(const TxQueue&) = delete;
  ~TxQueue() { clear(); }

  size_t size() const { return used_; }
  size_t capacity() const { return extra_ ? kMax : kInline; }

  void clear() {
    free(extra_);
    extra_ = nullptr;
    head_ = used_ = 0;
  }

  // A failed append leaves all queued bytes intact, including a wrapped head.
  // The optional allocator must be compatible with free().
  bool pushLine(const char* line, size_t n, void* (*allocate)(size_t) = malloc) {
    if (n >= kMax - used_) return false;  // reserve the trailing newline too
    if (!extra_ && used_ + n + 1 > kInline) {
      extra_ = static_cast<char*>(allocate(kMax - kInline));
      if (!extra_) return false;
      // The old head stays put. Move the suffix that wrapped around byte
      // 2047 to its new position immediately after the inline storage.
      if (head_ + used_ > kInline)
        memcpy(extra_, base_, head_ + used_ - kInline);
    }
    append(line, n);
    append("\n", 1);
    return true;
  }

  // Roll back a batch before drainTx() can send a partial page.
  void rollback(size_t before) {
    if (!before) clear();
    else if (before < used_) used_ = before;
  }

  size_t pop(char* out, size_t limit) {
    const size_t n = used_ < limit ? used_ : limit;
    size_t left = n;
    while (left) {
      const size_t part = contiguous(head_, left);
      memcpy(out, at(head_), part);
      head_ = (head_ + part) % capacity();
      out += part;
      left -= part;
    }
    used_ -= n;
    if (!used_) clear();
    return n;
  }

 private:
  static_assert(kMax >= 2 * kInline, "extension must fit the wrapped suffix");
  char base_[kInline];
  char* extra_ = nullptr;
  size_t head_ = 0;
  size_t used_ = 0;

  char* at(size_t i) { return i < kInline ? base_ + i : extra_ + (i - kInline); }
  static size_t contiguous(size_t i, size_t n) {
    const size_t remaining = (i < kInline ? kInline : kMax) - i;
    return n < remaining ? n : remaining;
  }
  void append(const char* src, size_t n) {
    while (n) {
      const size_t tail = (head_ + used_) % capacity();
      const size_t part = contiguous(tail, n);
      memcpy(at(tail), src, part);
      used_ += part;
      src += part;
      n -= part;
    }
  }
};

}  // namespace divble
