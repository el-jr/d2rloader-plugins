#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdint>

namespace ControllerInput {

// Standard XInput button bitmasks (defined locally so we never need xinput.h or static -lxinput)
inline constexpr uint16_t kBtnDpadUp        = 0x0001;
inline constexpr uint16_t kBtnDpadDown      = 0x0002;
inline constexpr uint16_t kBtnDpadLeft      = 0x0004;
inline constexpr uint16_t kBtnDpadRight     = 0x0008;
inline constexpr uint16_t kBtnStart         = 0x0010;
inline constexpr uint16_t kBtnBack          = 0x0020;
inline constexpr uint16_t kBtnLeftThumb     = 0x0040; // L3
inline constexpr uint16_t kBtnRightThumb    = 0x0080; // R3
inline constexpr uint16_t kBtnLeftShoulder  = 0x0100; // LB
inline constexpr uint16_t kBtnRightShoulder = 0x0200; // RB
inline constexpr uint16_t kBtnLeftTrigger   = 0x0400; // LT (synthesized from bLeftTrigger)
inline constexpr uint16_t kBtnRightTrigger  = 0x0800; // RT (synthesized from bRightTrigger)
inline constexpr uint16_t kBtnA             = 0x1000;
inline constexpr uint16_t kBtnB             = 0x2000;
inline constexpr uint16_t kBtnX             = 0x4000;
inline constexpr uint16_t kBtnY             = 0x8000;

struct RawGamepad {
	uint16_t wButtons;
	uint8_t  bLeftTrigger;
	uint8_t  bRightTrigger;
	int16_t  sThumbLX;
	int16_t  sThumbLY;
	int16_t  sThumbRX;
	int16_t  sThumbRY;
};

struct RawState {
	uint32_t   dwPacketNumber;
	RawGamepad Gamepad;
};

using XInputGetStateFn = uint32_t(WINAPI*)(uint32_t dwUserIndex, RawState* pState);

class Poller {
public:
	void Init() noexcept {
		if (initialized_) return;
		initialized_ = true;
		static constexpr const char* kDlls[] = {
			"xinput1_4.dll",
			"xinput1_3.dll",
			"xinput9_1_0.dll",
		};
		for (const char* name : kDlls) {
			HMODULE mod = LoadLibraryA(name);
			if (mod != nullptr) {
				auto fn = reinterpret_cast<XInputGetStateFn>(GetProcAddress(mod, "XInputGetState"));
				if (fn != nullptr) {
					module_   = mod;
					getState_ = fn;
					return;
				}
				FreeLibrary(mod);
			}
		}
	}

	bool IsAvailable() const noexcept {
		return getState_ != nullptr;
	}

	void ResetState() noexcept {
		prevButtons_    = 0;
		pressedButtons_ = 0;
		lastNavTick_    = 0;
	}

	// Poll on UI thread. Returns true if a controller is connected.
	bool Poll(uint64_t frameNumber) noexcept {
		pressedButtons_ = 0;
		if (getState_ == nullptr) return false;

		RawState st {};
		bool ok = false;
		if (activeSlot_ >= 0) {
			if (getState_(static_cast<uint32_t>(activeSlot_), &st) == 0) {
				ok = true;
			} else {
				activeSlot_ = -1;
				prevButtons_ = 0;
			}
		}

		// When no controller is cached, scan slots 0..3 once every ~60 frames (~1s) to stay near-zero cost.
		if (!ok) {
			if (lastScanFrame_ != 0 && frameNumber < lastScanFrame_ + 60) {
				return false;
			}
			lastScanFrame_ = frameNumber;
			for (int slot = 0; slot < 4; ++slot) {
				if (getState_(static_cast<uint32_t>(slot), &st) == 0) {
					activeSlot_ = slot;
					ok = true;
					break;
				}
			}
		}

		if (!ok) return false;

		uint16_t cur = st.Gamepad.wButtons;

		// Map left thumbstick past deadzone onto virtual D-Pad directions for smooth list navigation
		static constexpr int16_t kStickDeadzone = 16500;
		if (st.Gamepad.sThumbLY > kStickDeadzone)       cur |= kBtnDpadUp;
		else if (st.Gamepad.sThumbLY < -kStickDeadzone) cur |= kBtnDpadDown;
		if (st.Gamepad.sThumbLX < -kStickDeadzone)      cur |= kBtnDpadLeft;
		else if (st.Gamepad.sThumbLX > kStickDeadzone)  cur |= kBtnDpadRight;
		if (st.Gamepad.bLeftTrigger > 120)              cur |= kBtnLeftTrigger;
		if (st.Gamepad.bRightTrigger > 120)             cur |= kBtnRightTrigger;

		// Rising-edge presses
		uint16_t rising = static_cast<uint16_t>(cur & ~prevButtons_);

		// Gentle repeat for held D-Pad Up/Down (every 180ms) so scrolling long lists feels natural
		const ULONGLONG now = GetTickCount64();
		const uint16_t navMask = kBtnDpadUp | kBtnDpadDown;
		if ((rising & navMask) != 0) {
			lastNavTick_ = now;
		} else if ((cur & navMask) != 0 && (now - lastNavTick_) >= 180) {
			rising |= static_cast<uint16_t>(cur & navMask);
			lastNavTick_ = now;
		}

		prevButtons_    = cur;
		pressedButtons_ = rising;
		return true;
	}

	bool Pressed(uint16_t mask) const noexcept {
		return (pressedButtons_ & mask) != 0;
	}

	bool AnyPressed() const noexcept {
		return pressedButtons_ != 0;
	}

private:
	bool             initialized_    = false;
	HMODULE          module_         = nullptr;
	XInputGetStateFn getState_       = nullptr;
	int              activeSlot_     = -1;
	uint64_t         lastScanFrame_  = 0;
	uint16_t         prevButtons_    = 0;
	uint16_t         pressedButtons_ = 0;
	ULONGLONG        lastNavTick_    = 0;
};

} // namespace ControllerInput
