#include "pch.h"
#include "Scene/Lightning.h"

void Lightning::Reflect(PropertyVisitor& v)
{
	// 이름이 곧 씬 파일의 키. 바꾸면 기존 씬의 값이 기본값으로 돌아감.
	v.Float("height", height, 1.0f);
	v.Float("startSpread", startSpread, 0.5f);
	v.Float("targetSpread", targetSpread, 0.1f);
	v.Int("generations", generations);
	v.Float("jaggedness", jaggedness, 0.005f);
	v.Float("branchChance", branchChance, 0.01f);
	v.Float("branchLength", branchLength, 0.01f);
	v.Float("branchBrightness", branchBrightness, 0.01f);
	v.Float("width", width, 0.01f);
	v.Float("coreWidth", coreWidth, 0.01f);
	v.Float("minPixelWidth", minPixelWidth, 0.05f);
	v.Float3("color", color, 0.01f);
	v.Float("intensity", intensity, 0.5f);
	v.Float("softness", softness, 0.01f);
	v.Bool("autoStrike", autoStrike);
	v.Float("intervalMin", intervalMin, 0.05f);
	v.Float("intervalMax", intervalMax, 0.05f);
	v.Float("firstDelay", firstDelay, 0.05f);
	v.Int("strikeSerial", strikeSerial);
	v.Int("seed", seed);
	v.Float("leaderTime", leaderTime, 0.005f);
	v.Float("leaderBrightness", leaderBrightness, 0.01f);
	v.Int("strokes", strokes);
	v.Float("strokeGap", strokeGap, 0.005f);
	v.Float("strokeHold", strokeHold, 0.002f);
	v.Float("strokeDecay", strokeDecay, 0.002f);
	v.Float("afterglow", afterglow, 0.01f);
	v.Float("afterglowLevel", afterglowLevel, 0.005f);
	v.Int("lightCount", lightCount);
	v.Float("lightIntensity", lightIntensity, 1.0f);
	v.Float("lightRange", lightRange, 0.5f);
	v.Float("flashAmbient", flashAmbient, 0.05f);
	v.Float("flashSky", flashSky, 0.05f);
	v.Float("flashRange", flashRange, 5.0f);
}

SHERLOCK_BEHAVIOUR(Lightning)
