#pragma once

#include <D2RLPlugin/api.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <string>
#include <vector>

namespace NativeTooltip {

class Renderer {
public:
	void Set(bool visible, const std::string& text, float anchorX, float anchorY) noexcept {
		std::lock_guard<std::mutex> lock(mu_);
		visible_ = visible && !text.empty();
		text_    = text;
		anchorX_ = anchorX;
		anchorY_ = anchorY;
	}

	void Clear() noexcept {
		std::lock_guard<std::mutex> lock(mu_);
		visible_ = false;
	}

	void Shutdown(const D2RL::PluginContext* ctx, const D2RL::OverlayService* overlay) noexcept {
		if (font_ != 0 && overlay && overlay->releaseFont) {
			(void)overlay->releaseFont(ctx, font_);
			font_ = 0;
		}
		calibScreenH_ = 0.0f;
		calibSize_    = 0.0f;
	}

	void Draw(const D2RL::PluginContext* ctx, const D2RL::OverlayService* overlay, const D2RL::Overlay::Frame* frame) noexcept {
		if (!ctx || !overlay || !frame) return;

		bool vis = false;
		std::string text;
		float anchorX = 0.0f;
		float anchorY = 0.0f;
		{
			std::lock_guard<std::mutex> lock(mu_);
			vis     = visible_;
			text    = text_;
			anchorX = anchorX_;
			anchorY = anchorY_;
		}
		if (!vis || text.empty()) return;

		if (font_ == 0 && overlay->createFont) {
			D2RL::Overlay::FontDescription fd {};
			fd.structSize = D2RL::Overlay::FontDescriptionSize;
			fd.flags      = D2RL::Overlay::FontFlags::None;
			fd.source     = D2RL::Overlay::FontSource::GameFace;
			fd.name       = "Exocet";
			(void)overlay->createFont(ctx, &fd, &font_);
		}

		const float scale      = (frame->screenHeight > 1.0f) ? (frame->screenHeight / 2160.0f) : 0.6667f;
		const float targetCapH = 28.5f * scale;
		const bool  useStyled  = (font_ != 0 && overlay->drawStyledText != nullptr);
		const bool  canMeasure = useStyled && (overlay->measureStyledText != nullptr);

		float fontSize = 54.0f * scale;
		if (canMeasure) {
			if (std::fabs(frame->screenHeight - calibScreenH_) > 1.0f || calibSize_ <= 1.0f) {
				const float trialSize = 54.0f * scale;
				D2RL::Overlay::TextStyle trialStyle {};
				trialStyle.structSize = D2RL::Overlay::TextStyleSize;
				trialStyle.flags      = D2RL::Overlay::TextStyleFlags::None;
				trialStyle.size       = trialSize;
				trialStyle.alignment  = D2RL::Overlay::TextAlignment::Left;
				trialStyle.color      = { 1.0f, 1.0f, 1.0f, 1.0f };
				D2RL::Overlay::Rect bW {};
				if (overlay->measureStyledText(ctx, font_, "W", 1, &trialStyle, &bW) == D2RL::Overlay::Result::Success) {
					const float measuredCapH = bW.bottom - bW.top;
					if (measuredCapH > 1.0f) {
						calibSize_    = trialSize * (targetCapH / measuredCapH);
						calibScreenH_ = frame->screenHeight;
					}
				}
			}
			if (calibSize_ > 1.0f) {
				fontSize = calibSize_;
			}
		}

		const float shadowOff = (std::max)(1.0f, 1.5f * scale);
		D2RL::Overlay::TextStyle style {};
		style.structSize   = D2RL::Overlay::TextStyleSize;
		style.flags        = D2RL::Overlay::TextStyleFlags::None;
		style.size         = fontSize;
		style.alignment    = D2RL::Overlay::TextAlignment::Left;
		style.color        = { 1.0f, 1.0f, 1.0f, 1.0f };
		style.shadowColor  = { 0.0f, 0.0f, 0.0f, 0.75f };
		style.shadowOffset = { shadowOff, shadowOff };

		D2RL::Overlay::TextStyle measureStyle = style;
		measureStyle.shadowColor  = { 0.0f, 0.0f, 0.0f, 0.0f };
		measureStyle.shadowOffset = { 0.0f, 0.0f };

		// Split into lines
		struct LineInfo {
			std::string str;
			float       width   = 0.0f;
			float       inkOffX = 0.0f;
		};
		std::vector<LineInfo> lines;
		size_t pos = 0;
		while (pos <= text.size()) {
			const size_t nl = text.find('\n', pos);
			LineInfo li;
			li.str = (nl == std::string::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
			lines.push_back(std::move(li));
			if (nl == std::string::npos) break;
			pos = nl + 1;
		}
		if (lines.empty()) return;

		float capH    = targetCapH;
		float capOffY = 0.0f;
		float descExt = 0.0f;
		if (canMeasure) {
			D2RL::Overlay::Rect bCap {};
			if (overlay->measureStyledText(ctx, font_, "W", 1, &measureStyle, &bCap) == D2RL::Overlay::Result::Success) {
				if (bCap.bottom - bCap.top > 1.0f) {
					capH    = bCap.bottom - bCap.top;
					capOffY = bCap.top;
				}
			}
		}

		float maxLineW = 0.0f;
		for (auto& li : lines) {
			li.width = static_cast<float>(li.str.size()) * targetCapH * 0.65f;
			if (canMeasure && !li.str.empty()) {
				D2RL::Overlay::Rect bText {};
				if (overlay->measureStyledText(ctx, font_, li.str.c_str(), static_cast<uint32_t>(li.str.size()), &measureStyle, &bText) == D2RL::Overlay::Result::Success) {
					if (bText.right - bText.left > 1.0f) {
						li.width   = bText.right - bText.left;
						li.inkOffX = bText.left;
					}
					if (bText.bottom > capOffY + capH) {
						descExt = (std::max)(descExt, bText.bottom - (capOffY + capH));
					}
				}
			}
			if (li.width > maxLineW) maxLineW = li.width;
		}

		const float padX     = 22.5f * scale;
		const float padY     = (std::max)(24.5f * scale, descExt + 6.0f * scale);
		const float lineGap  = 16.0f * scale;
		const float lineStep = capH + lineGap;
		const float boxW     = maxLineW + padX * 2.0f;
		const float boxH     = (static_cast<float>(lines.size() - 1) * lineStep) + capH + padY * 2.0f;
		const float gapY     = 6.0f * scale;

		const float left = std::clamp(anchorX - boxW * 0.5f, 8.0f, (std::max)(8.0f, frame->screenWidth - boxW - 8.0f));
		const float top  = (std::max)(8.0f, anchorY - boxH - gapY);

		if (overlay->drawFilledRectangle) {
			D2RL::Overlay::FilledRectangleRequest bg {};
			bg.structSize = D2RL::Overlay::FilledRectangleRequestSize;
			bg.canvas     = frame->canvas;
			bg.rect       = { left, top, left + boxW, top + boxH };
			bg.color      = { 0.0f, 0.0f, 0.0f, 0.78f };
			bg.rounding   = 0.0f;
			(void)overlay->drawFilledRectangle(ctx, &bg);
		}

		for (size_t i = 0; i < lines.size(); ++i) {
			const auto& li = lines[i];
			if (li.str.empty()) continue;
			const float lineX = left + (boxW - li.width) * 0.5f;
			const float lineY = top + padY + static_cast<float>(i) * lineStep;
			if (useStyled) {
				D2RL::Overlay::Point p { lineX - li.inkOffX, lineY - capOffY };
				(void)overlay->drawStyledText(ctx, frame->canvas, font_, li.str.c_str(), static_cast<uint32_t>(li.str.size()), &p, &style);
			} else if (overlay->drawText) {
				D2RL::Overlay::TextRequest tr {};
				tr.structSize = D2RL::Overlay::TextRequestSize;
				tr.canvas     = frame->canvas;
				tr.position   = { lineX, lineY };
				tr.color      = { 1.0f, 1.0f, 1.0f, 1.0f };
				tr.textSize   = fontSize;
				tr.text       = li.str.c_str();
				tr.textLength = static_cast<uint32_t>(li.str.size());
				(void)overlay->drawText(ctx, &tr);
			}
		}
	}

private:
	std::mutex                mu_;
	bool                      visible_      = false;
	std::string               text_;
	float                     anchorX_      = 0.0f;
	float                     anchorY_      = 0.0f;
	D2RL::Overlay::FontHandle font_         = 0;
	float                     calibScreenH_ = 0.0f;
	float                     calibSize_    = 0.0f;
};

} // namespace NativeTooltip
