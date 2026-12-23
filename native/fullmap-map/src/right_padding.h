// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef FULLMAP_RIGHT_PADDING_H
#define FULLMAP_RIGHT_PADDING_H

namespace woc {
/* Zero means the full picture. Accept the first frame immediately, then
 * confirm a different framing on three consistent pictures. The detector
 * rounds to four pixels, so a one-step wobble within a crop can be ignored. */
class RightPadding {
public:
    bool initialized() const { return initialized_; }
    unsigned width() const { return width_; }

    unsigned observe(unsigned width)
    {
        last_ = width;
        if (!initialized_) {
            initialized_ = true;
            width_ = width;
        } else if (near(width, width_)) {
            confirmations_ = 0;
        } else if (!confirmations_ || !near(width, candidate_)) {
            candidate_ = width;
            confirmations_ = 1;
        } else if (++confirmations_ == 3) {
            width_ = width;
            confirmations_ = 0;
        }
        return width_;
    }

    unsigned repeat() { return initialized_ ? observe(last_) : width_; }

private:
    static bool near(unsigned a, unsigned b)
    {
        return a == b || (a && b && (a > b ? a - b : b - a) <= 4);
    }

    unsigned width_ = 0, candidate_ = 0, last_ = 0, confirmations_ = 0;
    bool initialized_ = false;
};
}  // namespace woc

#endif
