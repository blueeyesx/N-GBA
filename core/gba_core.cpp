#include "gba_core.hpp"
namespace ngba::core {
namespace {
class NativeBackendPlaceholder final : public EmulatorBackend {
public:
  bool load_rom(const std::string&) override { return false; }
  bool load_bios(const std::string&) override { return false; }
  void reset() override {}
  bool run_frame(Frame&) override { return false; }
  const char* name() const override { return "native core not connected to this adapter"; }
};
}
std::unique_ptr<EmulatorBackend> make_default_backend() {
  return std::unique_ptr<EmulatorBackend>(new NativeBackendPlaceholder());
}
GbaCore::GbaCore() : backend_(make_default_backend()) {}
bool GbaCore::load_rom(const std::string& path) {
  rom_loaded_ = backend_ && backend_->load_rom(path);
  if (rom_loaded_) rom_path_ = path;
  return rom_loaded_;
}
bool GbaCore::load_bios(const std::string& path) {
  if (!backend_ || !backend_->load_bios(path)) return false;
  bios_path_ = path;
  return true;
}
void GbaCore::reset() { if (backend_) backend_->reset(); }
bool GbaCore::run_frame() { return rom_loaded_ && backend_ && backend_->run_frame(frame_); }
const char* GbaCore::backend_name() const { return backend_ ? backend_->name() : "unavailable"; }
bool GbaCore::save_state(const std::string& path) {
  (void)path; return false;
}
bool GbaCore::load_state(const std::string& path) { (void)path; return false; }
}
