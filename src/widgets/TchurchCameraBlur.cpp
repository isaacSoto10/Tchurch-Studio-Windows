// SPDX-License-Identifier: GPL-2.0-or-later
#include "TchurchCameraBlur.hpp"

#include <obs-module.h>
#include <graphics/vec2.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <new>

namespace {
constexpr int maxStrength = 6;
constexpr int defaultStrength = 5;

// Dual-filter blur. Each pass uses bilinear samples with clamped edges, averaging premultiplied RGBA.
constexpr char shader[] = R"SHADER(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform float2 pixel_step;

sampler_state blur_sampler {
	Filter = Linear;
	AddressU = Clamp;
	AddressV = Clamp;
};

struct Vertex {
	float4 pos : POSITION;
	float2 uv : TEXCOORD0;
};

Vertex VSDefault(Vertex v) {
	v.pos = mul(float4(v.pos.xyz, 1.0), ViewProj);
	return v;
}

float4 PSDown(Vertex v) : TARGET {
	float2 d = pixel_step;
	float4 c = 4.0 * image.Sample(blur_sampler, v.uv);
	c += image.Sample(blur_sampler, v.uv + float2(-d.x, -d.y));
	c += image.Sample(blur_sampler, v.uv + float2( d.x, -d.y));
	c += image.Sample(blur_sampler, v.uv + float2(-d.x,  d.y));
	c += image.Sample(blur_sampler, v.uv + float2( d.x,  d.y));
	return c * 0.125;
}

float4 PSUp(Vertex v) : TARGET {
	float2 d = pixel_step;
	float4 c = image.Sample(blur_sampler, v.uv + float2(-2.0 * d.x, 0.0));
	c += image.Sample(blur_sampler, v.uv + float2(2.0 * d.x, 0.0));
	c += image.Sample(blur_sampler, v.uv + float2(0.0, -2.0 * d.y));
	c += image.Sample(blur_sampler, v.uv + float2(0.0, 2.0 * d.y));
	c += 2.0 * image.Sample(blur_sampler, v.uv + float2(-d.x, -d.y));
	c += 2.0 * image.Sample(blur_sampler, v.uv + float2( d.x, -d.y));
	c += 2.0 * image.Sample(blur_sampler, v.uv + float2(-d.x,  d.y));
	c += 2.0 * image.Sample(blur_sampler, v.uv + float2( d.x,  d.y));
	return c / 12.0;
}

technique Down {
	pass { vertex_shader = VSDefault(v); pixel_shader = PSDown(v); }
}
technique Up {
	pass { vertex_shader = VSDefault(v); pixel_shader = PSUp(v); }
}
)SHADER";

struct Blur {
	obs_source_t *context = nullptr;
	gs_effect_t *effect = nullptr;
	gs_eparam_t *image = nullptr;
	gs_eparam_t *step = nullptr;
	std::atomic<int> strength{defaultStrength};
	std::array<gs_texrender_t *, maxStrength> levels{};

	bool beginLevel(int index, uint32_t width, uint32_t height, gs_color_space space)
	{
		auto &target = levels[index];
		const auto format = gs_get_format_from_space(space);
		if (target && gs_texrender_get_format(target) != format) {
			gs_texrender_destroy(target);
			target = nullptr;
		}
		if (!target)
			target = gs_texrender_create(format, GS_ZS_NONE);
		gs_texrender_reset(target);
		if (!gs_texrender_begin_with_color_space(target, width, height, space))
			return false;
		gs_ortho(0.0f, float(width), 0.0f, float(height), -100.0f, 100.0f);
		return true;
	}

	void setStep(uint32_t width, uint32_t height)
	{
		vec2 size;
		vec2_set(&size, 0.5f / float(width), 0.5f / float(height));
		gs_effect_set_vec2(step, &size);
	}

	void draw(gs_texture_t *input, uint32_t width, uint32_t height, const char *technique)
	{
		setStep(gs_texture_get_width(input), gs_texture_get_height(input));
		gs_effect_set_texture_srgb(image, input);
		while (gs_effect_loop(effect, technique))
			gs_draw_sprite(input, 0, width, height);
	}
};

void update(void *data, obs_data_t *settings)
{
	auto *blur = static_cast<Blur *>(data);
	blur->strength.store(int(std::clamp<int64_t>(obs_data_get_int(settings, "strength"), 0, maxStrength)),
			     std::memory_order_relaxed);
}

void destroy(void *data)
{
	auto *blur = static_cast<Blur *>(data);
	obs_enter_graphics();
	for (auto *level : blur->levels)
		gs_texrender_destroy(level);
	gs_effect_destroy(blur->effect);
	obs_leave_graphics();
	delete blur;
}

void *create(obs_data_t *settings, obs_source_t *context)
{
	auto *blur = new (std::nothrow) Blur;
	if (!blur)
		return nullptr;
	blur->context = context;
	obs_enter_graphics();
	blur->effect = gs_effect_create(shader, "tchurch-camera-blur.effect", nullptr);
	if (blur->effect) {
		blur->image = gs_effect_get_param_by_name(blur->effect, "image");
		blur->step = gs_effect_get_param_by_name(blur->effect, "pixel_step");
	}
	obs_leave_graphics();
	if (!blur->image || !blur->step) {
		destroy(blur);
		return nullptr;
	}
	update(blur, settings);
	return blur;
}

void render(void *data, gs_effect_t *)
{
	auto &blur = *static_cast<Blur *>(data);
	auto *target = obs_filter_get_target(blur.context);
	const int strength = blur.strength.load(std::memory_order_relaxed);
	if (!target || !strength) {
		obs_source_skip_video_filter(blur.context);
		return;
	}
	const uint32_t width = obs_source_get_base_width(target), height = obs_source_get_base_height(target);
	const auto space = gs_get_color_space();
	if (!obs_source_process_filter_begin_with_color_space(blur.context, gs_get_format_from_space(space), space,
							      OBS_NO_DIRECT_RENDERING))
		return;

	uint32_t w = std::max(1u, (width + 1) / 2), h = std::max(1u, (height + 1) / 2);
	if (!blur.beginLevel(0, w, h, space)) {
		obs_source_process_filter_end(blur.context, obs_get_base_effect(OBS_EFFECT_DEFAULT), width, height);
		return;
	}
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
	blur.setStep(width, height);
	obs_source_process_filter_tech_end(blur.context, blur.effect, w, h, "Down");
	gs_texrender_end(blur.levels[0]);

	const bool previousSRGB = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);
	int last = 0;
	auto *input = gs_texrender_get_texture(blur.levels[last]);
	while (last + 1 < strength && (w > 1 || h > 1)) {
		w = std::max(1u, (w + 1) / 2);
		h = std::max(1u, (h + 1) / 2);
		if (!blur.beginLevel(last + 1, w, h, space))
			break;
		blur.draw(input, w, h, "Down");
		gs_texrender_end(blur.levels[++last]);
		input = gs_texrender_get_texture(blur.levels[last]);
	}

	while (last > 0) {
		auto *larger = gs_texrender_get_texture(blur.levels[--last]);
		w = gs_texture_get_width(larger);
		h = gs_texture_get_height(larger);
		if (!blur.beginLevel(last, w, h, space))
			break;
		blur.draw(input, w, h, "Up");
		gs_texrender_end(blur.levels[last]);
		input = gs_texrender_get_texture(blur.levels[last]);
	}
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	blur.draw(input, width, height, "Up");
	gs_enable_framebuffer_srgb(previousSRGB);
	gs_blend_state_pop();
}
} // namespace

extern "C" void tchurch_register_camera_blur(void)
{
	obs_source_info info{};
	info.id = "tchurch_camera_blur";
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_SRGB;
	info.get_name = [](void *) { return "Desenfoque de cámara"; };
	info.get_defaults = [](obs_data_t *settings) { obs_data_set_default_int(settings, "strength", defaultStrength); };
	info.get_properties = [](void *) {
		auto *properties = obs_properties_create();
		obs_properties_add_int_slider(properties, "strength", "Intensidad", 0, maxStrength, 1);
		return properties;
	};
	info.create = create;
	info.destroy = destroy;
	info.update = update;
	info.video_render = render;
	info.video_get_color_space = [](void *data, size_t count, const gs_color_space *spaces) {
		auto *target = obs_filter_get_target(static_cast<Blur *>(data)->context);
		return target ? obs_source_get_color_space(target, count, spaces) : GS_CS_SRGB;
	};
	obs_register_source(&info);
}
