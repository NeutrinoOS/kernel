#pragma once

#include "drivers/console/framebuffer.hpp"

namespace aarch64::ramfb {

// Configures QEMU's standalone RAM framebuffer through the virt machine's
// fw_cfg MMIO transport. This is a bootstrap transport, not a hardware driver.
bool initialize(Framebuffer& framebuffer);
void publish(const Framebuffer& framebuffer);
bool preview_requested();

}  // namespace aarch64::ramfb
