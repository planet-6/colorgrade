#pragma once
#include <FFGLSDK.h>

// Lumetri "Basic Correction" as one live FFGL effect: tone and colour, every
// parameter animatable and mappable to MIDI/OSC.
//
// The odd one out in this repo. Chaser, Bumper, Random, Outliner and Tiler all
// read Resolume's Advanced Output geometry off disk and act per slice; this one
// reads nothing, knows nothing about slices, and touches every pixel the same
// way. That is what lets it sit on a clip, a layer, a group or the whole
// composition without caring which -- Resolume offers an FF_EFFECT at all four
// levels by itself, there is nothing to implement for it.
//
// It exists to move colour correction off the LED processor and into the show:
// on the processor a correction is baked into hardware, applies to everything
// at once, and cannot be changed mid-show.
class ColorGradePlugin : public CFFGLPlugin
{
public:
	ColorGradePlugin();
	~ColorGradePlugin();

	FFResult InitGL( const FFGLViewportStruct* vp ) override;
	FFResult ProcessOpenGL( ProcessOpenGLStruct* pGL ) override;
	FFResult DeInitGL() override;

	FFResult SetFloatParameter( unsigned int dwIndex, float value ) override;
	float    GetFloatParameter( unsigned int index ) override;
	// Overridden purely to be failure-proof -- returning FF_FAIL from any
	// parameter setter makes the SDK delete the instance before InitGL ever
	// runs, with nothing logged. See the .cpp.
	FFResult SetTextParameter( unsigned int index, const char* value ) override;

private:
	// Registers one FF_TYPE_STANDARD parameter whose values travel in REAL
	// units (-100..100, 0.5..1.5, ...) rather than normalised 0..1. See the
	// .cpp for why that is the correct convention and what it cost to learn.
	void AddRangedParam( unsigned int index, const char* name, float defaultValue, float lo, float hi );

	ffglex::FFGLShader     shader;
	ffglex::FFGLScreenQuad quad;

	// -- Colour --
	float saturation = 100.0f;// %
	float vibrance   = 0.0f;

	// -- Light --
	float exposure   = 0.0f;// EV
	float contrast   = 0.0f;
	float highlights = 0.0f;
	float shadows    = 0.0f;
	float whites     = 0.0f;
	float blacks     = 0.0f;

	// -- The LED processor's own two controls --
	float gamma = 1.0f;
	// Per cent, 100 = unity. The LED processor's "channel gain".
	float gainR = 100.0f;
	float gainG = 100.0f;
	float gainB = 100.0f;

	// -- Output --
	float mix    = 100.0f;// %
	bool  dither = true;
	bool  bypass = false;

	int  instanceId         = 0;
	bool loggedProcessEntry = false;
	bool loggedFirstRender  = false;
};
