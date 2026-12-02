// ColorGrade: Lumetri "Basic Correction" as one FFGL effect -- tone and colour, every parameter live and mappable to MIDI/OSC. Unlike every
// other plugin in this repo it knows nothing about Advanced Output slices: it
// is a plain full-frame colour operator, so it works identically on a clip, a
// layer, a group and the composition.
//
// ORDER MATTERS. The sequence below is the whole difference between a grade
// and something that looks digital, and it is the order Lumetri/Lightroom use:
//
//   un-premultiply -> sRGB to linear -> gain -> exposure -> contrast
//   -> zone masks -> vibrance -> saturation -> linear to sRGB -> gamma
//   -> mix -> dither -> re-premultiply
//
// Everything from gain to saturation happens in LINEAR light. Doing
// tone work on gamma-encoded values is what makes shadows go muddy and
// highlights go plastic.

uniform sampler2D InputTexture;
uniform vec2 MaxUV;

// Per-channel gain on LINEAR light -- the LED processor's "channel gain".
// 1,1,1 = off. There is no white balance here on purpose: Temperature/Tint and
// the CAT02 adaptation behind them were removed at the user's request, since
// the source material is already balanced and the wall is not.
uniform vec3 Gain;

uniform float Exposure;  // EV, -2..+2
uniform float Contrast;  // -100..+100
uniform float Highlights;// -100..+100
uniform float Shadows;   // -100..+100
uniform float Whites;    // -100..+100
uniform float Blacks;    // -100..+100
uniform float Gamma;     // 0.5..1.5, 1.0 = off
uniform float Vibrance;  // -100..+100
uniform float Saturation;// 0..2, 1.0 = off
uniform float Mix;       // 0..1
uniform float DitherOn;  // 0 or 1
uniform float BypassOn;  // 0 or 1

in vec2 uv;
out vec4 fragColor;

const vec3 kLumaRec709 = vec3( 0.2126, 0.7152, 0.0722 );

// How much a slider at its end actually does. These two exist so that +100 is
// a strong grade rather than a broken image: the sliders are named and
// numbered like Lumetri's, so they should also LAND roughly like Lumetri's,
// and 1.0 here (a full stop per zone, a 2x gamma on contrast) was visibly past
// that. Changing either changes the meaning of every saved value, so they are
// constants in one place rather than magic numbers inline.
const float kContrastStrength = 0.6;// Contrast +100 -> exponent 2^0.6 = 1.52
const float kZoneStops        = 0.75;// a zone slider at +/-100 -> +/-0.75 stop
// Blacks is the exception and is additive -- see the zone block below. 0.010 of
// linear light is about 25/255 once encoded, so Blacks +100 lifts pure black to
// a clearly milky shadow and -100 crushes everything under 25 to true black.
const float kBlackLift        = 0.010;

// The real sRGB transfer function, linear segment and all -- NOT pow(x, 2.2).
// The two differ by up to ~3/255 in the bottom of the range, which is exactly
// where an IMAG feed lives and exactly where banding shows first.
vec3 SrgbToLinear( vec3 c )
{
	c = max( c, vec3( 0.0 ) );
	vec3 lo = c / 12.92;
	vec3 hi = pow( ( c + 0.055 ) / 1.055, vec3( 2.4 ) );
	return mix( lo, hi, step( vec3( 0.04045 ), c ) );
}

vec3 LinearToSrgb( vec3 c )
{
	c = max( c, vec3( 0.0 ) );
	vec3 lo = c * 12.92;
	vec3 hi = 1.055 * pow( c, vec3( 1.0 / 2.4 ) ) - 0.055;
	return mix( lo, hi, step( vec3( 0.0031308 ), c ) );
}

// Two decorrelated uniform samples per pixel. Their DIFFERENCE is a triangular
// PDF, which is what actually removes banding rather than merely hiding it
// behind noise -- a single uniform sample does not.
//
// The sin() here looks like an obvious thing to optimise away and IS NOT.
// Replacing it with the usual multiply-and-fract integer hash (no
// transcendentals at all) was measured with tools/bench.cpp and came out
// 0.209 ms against 0.208 ms at 1920x1080 -- identical, inside the noise. This
// GPU has a fast hardware sin. Dither in total costs about 0.028 ms at
// 1536x1024, roughly a sixth of the active grade, and none of that sixth is
// the sin. Don't spend the change again.
float Hash( vec2 p )
{
	return fract( sin( dot( p, vec2( 12.9898, 78.233 ) ) ) * 43758.5453 );
}

void main()
{
	vec2 texUV = uv * MaxUV;
	vec4 srcPremul = texture( InputTexture, texUV );

	// THE EARLY OUT, and it covers three cases that are all the same thing:
	// Bypass, Mix at zero, and every slider sitting at its neutral value. All
	// three must return the input BYTE FOR BYTE -- no un-premultiply round
	// trip, no dither, nothing. Bypass is the A/B button during a show and an
	// A/B that is not bit-exact is worse than useless; the neutral case is the
	// promise that adding this effect and touching nothing changes nothing.
	//
	// It is also the single biggest optimisation here. Every one of these
	// comparisons is on a UNIFORM, so the whole frame takes the same branch and
	// there is no divergence: an idle instance sitting in a stack drops from
	// the full cost to roughly a texture copy. Measured, not assumed.
	//
	// Deliberately computed in the shader rather than handed down as a flag
	// from ProcessOpenGL, so that tools/render.cpp -- which sets the uniforms
	// itself and knows nothing about the plugin -- exercises the real thing.
	bool anythingSet = Saturation != 1.0 || Vibrance != 0.0
	                || Exposure != 0.0 || Contrast != 0.0
	                || Highlights != 0.0 || Shadows != 0.0
	                || Whites != 0.0 || Blacks != 0.0
	                || Gamma != 1.0 || Gain != vec3( 1.0 );

	if( BypassOn > 0.5 || Mix <= 0.0 || !anythingSet )
	{
		fragColor = srcPremul;
		return;
	}

	// The host feeds premultiplied colours; unpremultiply so the colour maths
	// below is straight, then premultiply again at the end. Skipping this
	// tints the edge of every keyed or faded layer as soon as Exposure moves.
	float srcA   = srcPremul.a;
	vec3  srcRGB = srcA > 0.0001 ? srcPremul.rgb / srcA : vec3( 0.0 );
	srcRGB       = clamp( srcRGB, 0.0, 1.0 );

	vec3 c = SrgbToLinear( srcRGB );

	// --- per-channel gain ---
	c *= Gain;
	// pow() of a negative is a NaN and a NaN paints a black pixel, so nothing
	// downstream ever sees one.
	c = max( c, vec3( 0.0 ) );

	// --- exposure ---
	c *= exp2( Exposure );

	// --- contrast around middle grey ---
	// Pivoting on 0.18 is why raising contrast does not also raise brightness.
	float k = exp2( Contrast / 100.0 * kContrastStrength );// -100..100 -> 0.66 .. 1.52
	c       = 0.18 * pow( max( c / 0.18, 1e-5 ), vec3( k ) );

	// --- zone masks ---
	// Built on GAMMA-CODED luminance so the zones land where the eye puts
	// them, and deliberately OVERLAPPING: with tight, disjoint edges the
	// transitions become visible as haloes on faces and smoke. If a halo ever
	// shows up, widen these ranges, never narrow them.
	float L   = dot( c, kLumaRec709 );
	float Lg  = pow( max( L, 0.0 ), 1.0 / 2.2 );

	float mBlk = 1.0 - smoothstep( 0.00, 0.25, Lg );
	float mShd = 1.0 - smoothstep( 0.05, 0.60, Lg );
	float mHil = smoothstep( 0.40, 0.95, Lg );
	float mWht = smoothstep( 0.75, 1.00, Lg );

	// BLACKS IS A LIFT, NOT A LOCAL EXPOSURE, and it is the only one of the
	// four that is additive.
	//
	// A multiply cannot move black at all -- 0 * k is 0 no matter what k is --
	// and barely moves what is near it, because its zone is exactly where the
	// signal is smallest. Measured over the whole slider, the multiply version
	// moved the bottom of the grey ramp by at most 5 levels and pure black by
	// none, which is why it read on screen as "Blacks does not work".
	//
	// A pedestal is also what the control actually means: Blacks sets where the
	// black point clips. Lifting it washes the shadows out, which is correct
	// here and is precisely what you do NOT want from Shadows -- hence the two
	// different operators.
	c += vec3( Blacks / 100.0 * kBlackLift * mBlk );
	c = max( c, vec3( 0.0 ) );

	// The other three stay LOCAL EXPOSURES, i.e. multiplies. Adding here would
	// wash colour towards grey as soon as you lift the shadows.
	c *= exp2( Shadows / 100.0 * kZoneStops * mShd );
	c *= exp2( Highlights / 100.0 * kZoneStops * mHil );
	c *= exp2( Whites / 100.0 * kZoneStops * mWht );

	// --- vibrance: the less saturated a pixel already is, the more it gets ---
	{
		float mx  = max( max( c.r, c.g ), c.b );
		float mn  = min( min( c.r, c.g ), c.b );
		float sat = ( mx > 1e-5 ) ? ( mx - mn ) / mx : 0.0;
		float vb  = Vibrance / 100.0 * ( 1.0 - sat );
		float Lv  = dot( c, kLumaRec709 );
		c         = mix( vec3( Lv ), c, 1.0 + vb );
		c         = max( c, vec3( 0.0 ) );
	}

	// --- saturation: global, on the luminance recomputed AFTER vibrance ---
	{
		float Ls = dot( c, kLumaRec709 );
		c        = mix( vec3( Ls ), c, Saturation );
		c        = max( c, vec3( 0.0 ) );
	}

	vec3 graded = LinearToSrgb( c );

	// --- gamma, on the encoded value ---
	// This is the display/processor kind of gamma, not a linear-light one, so
	// it belongs after the encode. out = in^(1/gamma): gamma above 1 lifts the
	// midtones, which is the direction every LED processor uses.
	if( abs( Gamma - 1.0 ) > 1e-4 )
		graded = pow( max( graded, vec3( 0.0 ) ), vec3( 1.0 / max( Gamma, 0.01 ) ) );

	// CLAMP BEFORE THE MIX, not only after it. `graded` is an un-clamped sRGB
	// value: a grade that clips leaves it well above 1.0 (Exposure +2 on a mid
	// grey reaches ~1.8), and blending 50% of 1.8 with the original still lands
	// above 1.0, so the visible result is identical to Mix 100%. Measured on
	// the old code: grey 152 under Exposure +2 / Contrast +60 hit 255 at Mix
	// 25% and then sat there -- three quarters of the slider did nothing.
	// Mix must always blend the original with what you actually SEE at 100%.
	graded = clamp( graded, 0.0, 1.0 );

	vec3 outRGB = mix( srcRGB, graded, Mix );

	// --- dither, LAST ---
	// Triangular PDF (the difference of two uniform samples), +/-0.5 LSB,
	// applied after everything else because it only means anything as the last
	// operation before the 8-bit write. SPEC.md puts it before the Mix; that
	// is wrong in a way that shows up at Mix 50%, where blending with the
	// undithered original would halve the amplitude back under 1 LSB and the
	// banding returns. Mix = 0 and the neutral case never reach here at all --
	// they took the early out above -- so both stay bit-exact.
	if( DitherOn > 0.5 )
	{
		float r1 = Hash( gl_FragCoord.xy );
		float r2 = Hash( gl_FragCoord.xy + vec2( 17.0, 23.0 ) );
		outRGB += vec3( ( r1 - r2 ) / 255.0 );
	}

	outRGB = clamp( outRGB, 0.0, 1.0 );

	fragColor = vec4( outRGB * srcA, srcA );
}
