/*
 * ControllerPrompt.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "ControllerPrompt.h"
#include "../GameEngine.h"
#include "../render/EFont.h"
#include "../render/IFont.h"
#include "../render/IRenderHandler.h"
#include "render/Canvas.h"
#include "render/IImage.h"

namespace ControllerPrompt
{
std::optional<Glyph> resolve(Family family, const std::vector<std::string> & bindings, State state)
{
	if(family == Family::UNKNOWN || bindings.empty())
		return std::nullopt;

	std::string suffix = "normal";
	if(state == State::PRESSED)
		suffix = "pressed";
	else if(state == State::DISABLED)
		suffix = "disabled";
	Glyph result;
	result.state = state;
	if(bindings.size() == 1)
	{
		const auto & binding = bindings.front();
		const auto faceIndex = std::string("abxy").find(binding);
		if(binding.size() == 1 && faceIndex != std::string::npos)
		{
			result.source = Rect(0, 0, 24, 24);
			if(family == Family::PLAYSTATION)
				result.image = "controllerActionBar/playstation-" + binding + "-" + suffix + ".png";
			else
			{
				result.image = "controllerActionBar/generic-face-" + suffix + ".png";
				const std::string labels = family == Family::NINTENDO ? "BAYX" : "ABXY";
				result.label = labels[faceIndex];
			}
			return result;
		}
		if((binding == "leftshoulder" || binding == "rightshoulder") && state != State::DISABLED)
		{
			const std::string prefix = family == Family::PLAYSTATION ? "playstation" : "generic";
			result.image = "controllerActionBar/" + prefix + "-shoulders-" + suffix + ".png";
			result.source = Rect(binding == "leftshoulder" ? 0 : 36, 0, 36, 20);
			return result;
		}
	}

	// Unrecognized and compound remaps retain their exact configured names.
	result.label = boost::join(bindings, " / ");
	const auto font = ENGINE->renderHandler().loadFont(FONT_SMALL);
	result.source = Rect(0, 0, static_cast<int>(font->getStringWidth(result.label)) + 12,
		std::max(24, static_cast<int>(font->getLineHeight()) + 6));
	return result;
}

std::optional<Glyph> resolveBadge(Family family, const std::vector<std::string> & bindings, State state)
{
	if(family == Family::UNKNOWN || bindings.empty())
		return std::nullopt;

	// of several buttons, the first one, as there is room for one
	const auto & binding = bindings.front();
	if(binding.size() == 1)
		return resolve(family, {binding}, state);

	Glyph result;
	result.state = state;
	if(binding.rfind("dp", 0) == 0)
	{
		result.dpad = binding.substr(2);
		result.source = Rect(0, 0, 15, 15);
		return result;
	}

	static const std::map<std::string, std::string> labels = {
		{"leftshoulder", "L"}, {"rightshoulder", "R"}, {"lefttrigger", "ZL"}, {"righttrigger", "ZR"},
		{"back", "-"}, {"start", "+"}, {"leftstick", "LS"}, {"rightstick", "RS"}};
	const auto label = labels.find(binding);
	if(label == labels.end())
		return std::nullopt;
	result.label = label->second;
	const auto font = ENGINE->renderHandler().loadFont(FONT_TINY);
	result.source = Rect(0, 0, std::max(15, static_cast<int>(font->getStringWidth(result.label)) + 6),
		static_cast<int>(font->getLineHeight()) + 4);
	return result;
}

void Renderer::draw(Canvas & canvas, const Glyph & glyph, const Point & position)
{
	if(!glyph.dpad.empty() || (glyph.image.empty() && glyph.source.h < 20))
	{
		const Rect area(position, glyph.source.dimensions());
		const ColorRGBA border(91, 64, 37);
		const ColorRGBA dark = glyph.state == State::DISABLED ? ColorRGBA(115, 105, 92) : ColorRGBA(58, 40, 20);
		canvas.drawColor(area, glyph.state == State::PRESSED ? ColorRGBA(208, 186, 134) : ColorRGBA(233, 217, 174));
		canvas.drawBorder(area, border);
		if(glyph.dpad.empty())
		{
			canvas.drawText(area.center(), FONT_TINY, dark, ETextAlignment::CENTER, glyph.label);
			return;
		}
		// a cross of 3x3 cells, with the arm of this direction in red
		const Point cell = area.topLeft() + Point(3, 3);
		const std::map<std::string, Point> arms = {{"up", {1, 0}}, {"down", {1, 2}}, {"left", {0, 1}}, {"right", {2, 1}}};
		canvas.drawColor(Rect(cell + Point(3, 0), Point(3, 9)), dark);
		canvas.drawColor(Rect(cell + Point(0, 3), Point(9, 3)), dark);
		const auto arm = arms.find(glyph.dpad);
		if(arm != arms.end())
			canvas.drawColor(Rect(cell + arm->second * 3, Point(3, 3)),
				glyph.state == State::DISABLED ? ColorRGBA(190, 140, 130) : ColorRGBA(200, 30, 30));
		return;
	}

	const ColorRGBA foreground = glyph.state == State::DISABLED ? ColorRGBA(115, 105, 92) : ColorRGBA(58, 40, 20);
	if(!glyph.image.empty())
	{
		auto & image = images[glyph.image];
		if(!image)
			image = ENGINE->renderHandler().loadImage(ImagePath::builtin(glyph.image), EImageBlitMode::COLORKEY);
		canvas.draw(image, position, glyph.source);
	}
	else
	{
		auto background = ColorRGBA(233, 217, 174);
		if(glyph.state == State::PRESSED)
			background = ColorRGBA(208, 186, 134);
		else if(glyph.state == State::DISABLED)
			background = ColorRGBA(225, 219, 204);
		const Rect area(position, glyph.source.dimensions());
		canvas.drawColor(area, background);
		canvas.drawBorder(area, ColorRGBA(91, 64, 37));
	}
	if(!glyph.label.empty())
		canvas.drawText(position + glyph.source.dimensions() / 2, FONT_SMALL, foreground, ETextAlignment::CENTER, glyph.label);
}
}
