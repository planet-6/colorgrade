#include "ColorGradePlugin.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <dlfcn.h>
#include <fstream>
#include <sstream>
#include <string>

using namespace ffglex;

namespace
{
// Flat, group-free parameter list in panel order -- no SetParamGroup calls
// anywhere, on purpose, same as Tiler and Outliner. SPEC.md asks for four
// collapsable groups; groups render in Resolume as sections you have to click
// open before you can see anything, which the user asked to get rid of.
//
// The ORDER follows Lumetri's Basic Correction panel read top to bottom, minus
// the White Balance block, so that the plugin and Premiere can be worked side
// by side without translating between them.
//
// THERE IS NO WHITE BALANCE HERE, and that is deliberate. Temperature, Tint
// and the CAT02 chromatic adaptation behind them were removed at the user's
// request: the material going to the wall is already balanced, and what is
// actually wrong is the wall. R/G/B Gain stays because it is the control the
// LED processor itself offers. Restoring Temperature/Tint means restoring
// src/WhiteBalance.{h,cpp} and tools/test_wb.cpp from git history, not writing
// them again.
constexpr unsigned int PT_SATURATION = 0;
constexpr unsigned int PT_VIBRANCE   = 1;

constexpr unsigned int PT_EXPOSURE   = 2;
constexpr unsigned int PT_CONTRAST   = 3;
constexpr unsigned int PT_HIGHLIGHTS = 4;
constexpr unsigned int PT_SHADOWS    = 5;
constexpr unsigned int PT_WHITES     = 6;
constexpr unsigned int PT_BLACKS     = 7;

constexpr unsigned int PT_GAMMA  = 8;
constexpr unsigned int PT_GAIN_R = 9;
constexpr unsigned int PT_GAIN_G = 10;
constexpr unsigned int PT_GAIN_B = 11;

constexpr unsigned int PT_MIX    = 12;
constexpr unsigned int PT_DITHER = 13;
constexpr unsigned int PT_BYPASS = 14;

// THE RULE FOR EVERY RANGE HERE: the neutral value sits at the CENTRE of the
// slider's travel, and the ends of the travel are settings a colourist would
// actually use. A Resolume slider is a drag, not a typed number, so the range
// IS the resolution: a range four times wider makes every mouse movement four
// times coarser. Widening any of these back "so it can do more" takes the fine
// control away again.
constexpr float kToneMin = -100.0f;// Vibrance and the six -100..+100 controls
constexpr float kToneMax = 100.0f;

constexpr float kSaturationMin = 0.0f;// per cent
constexpr float kSaturationMax = 200.0f;

// +/-2 EV. Lumetri's slider goes further, but a live show correction is a
// third of a stop at a time; a camera two stops out needs fixing at the camera.
constexpr float kExposureMin = -2.0f;
constexpr float kExposureMax = 2.0f;

// 0.5..1.5, so 1.0 is exactly centred.
constexpr float kGammaMin = 0.5f;
constexpr float kGammaMax = 1.5f;

// 50..150% per channel, 100% = unity and dead centre. 0% would switch a
// channel off entirely, which is a fault condition, not a grade.
constexpr float kGainMin = 50.0f;
constexpr float kGainMax = 150.0f;

constexpr float kMixMin = 0.0f;// per cent
constexpr float kMixMax = 100.0f;

// Shader sources load from disk at InitGL for a fast dev loop. InitGL runs
// once per instance load, so a shader edit still needs the effect removed and
// re-added in Resolume.
//
// Razvojni build bere iz izvorne mape (COLORGRADE_SHADER_DIR). Build za izdajo
// (COLORGRADE_BUNDLE_SHADERS=ON) te definicije nima in bere iz
// Contents/Resources lastnega bundla. Pot do bundla da dladdr na funkciji v tem
// modulu, ne CFBundle po identifikatorju: če sta v Areni hkrati razvojna in
// prenesena kopija z istim identifikatorjem, bi CFBundle lahko vrnil napačno.
std::string ShaderDirectory()
{
#ifdef COLORGRADE_SHADER_DIR
	return COLORGRADE_SHADER_DIR;
#else
	Dl_info info{};
	if( dladdr( reinterpret_cast< const void* >( &ShaderDirectory ), &info ) == 0 || info.dli_fname == nullptr )
		return std::string();
	// .../ColorGrade.bundle/Contents/MacOS/ColorGrade -> .../Contents/Resources
	std::string path = info.dli_fname;
	for( int i = 0; i < 2; ++i )
	{
		const size_t slash = path.rfind( '/' );
		if( slash == std::string::npos )
			return std::string();
		path.erase( slash );
	}
	return path + "/Resources";
#endif
}

std::string LoadShaderFile( const char* filename )
{
	std::ostringstream path;
	path << ShaderDirectory() << "/" << filename;
	std::ifstream      file( path.str() );
	if( !file )
	{
		// Brez tega bi manjkajoč shader v Areni pomenil le "vert 0 bytes".
		const std::string msg = "ColorGrade: cannot open shader " + path.str();
		FFGLLog::LogToHost( msg.c_str() );
		return std::string();
	}
	std::ostringstream contents;
	contents << file.rdbuf();
	return contents.str();
}

const char kGLSLVersion[] = "#version 410 core\n";

}// namespace

static CFFGLPluginInfo PluginInfo(
	PluginFactory< ColorGradePlugin >,
	"CGRD",                                                  // Plugin unique ID (max 4 chars)
	"Color Grade",                                           // Plugin name
	2,                                                       // API major version
	1,                                                       // API minor version
	1,                                                       // Plugin major version
	0,                                                       // Plugin minor version
	FF_EFFECT,                                               // Plugin type
	"Live colour correction: exposure, tone and colour",     // Description
	"github.com/planet-6/colorgrade"                         // About
);

// A parameter registered with SetParamRange speaks REAL UNITS, in both
// directions: the host displays the number given here, sends that same number
// to SetFloatParameter, and expects GetFloatParameter to return it. There is no
// normalisation anywhere and adding one is the bug this function exists to
// prevent.
//
// This is not a guess. ffglqs::Plugin::AddParam( shared_ptr<ParamRange> ) in
// the SDK (source/lib/ffglquickstart/FFGLPlugin.cpp) does exactly what this
// does, including the same workaround below, and ParamRange carries a separate
// GetNormalizedValue() precisely because the stored value is NOT normalised.
//
// What it cost to learn: the plugin originally ran every ranged parameter
// through a Normalize/Denormalize pair. At the defaults that is invisible --
// Denormalize( Normalize( x ) ) gives x back as long as the host echoes the
// default unchanged -- so it survived a full offscreen test suite and a round
// of in-Resolume testing. It broke the moment a range did not start at a value
// the round trip could survive: R Gain's default went in as 0.5, the host
// clamped it into the declared 50..150 range, sent back 50, and Denormalize
// turned that into a gain of 50.5x. Dropping the effect on a clip with every
// slider untouched blew the whole frame to white.
void ColorGradePlugin::AddRangedParam( unsigned int index, const char* name, float defaultValue, float lo, float hi )
{
	SetParamInfo( index, name, FF_TYPE_STANDARD, defaultValue );

	// CFFGLPluginManager::SetParamInfo clamps a FF_TYPE_STANDARD default into
	// 0..1, which would silently wreck every default outside that window (an
	// Exposure of 0 survives; a Gain of 100 becomes 1). Writing defaultFloatVal
	// afterwards is the SDK's own workaround for its own clamp.
	if( defaultValue < 0.0f || defaultValue > 1.0f )
	{
		ParamInfo* info = FindParamInfo( index );
		if( info != nullptr )
			info->defaultFloatVal = defaultValue;
	}

	SetParamRange( index, lo, hi );
}

ColorGradePlugin::ColorGradePlugin()
{
	SetMinInputs( 1 );
	SetMaxInputs( 1 );

	// -- Colour --
	AddRangedParam( PT_SATURATION, "Saturation", saturation, kSaturationMin, kSaturationMax );
	AddRangedParam( PT_VIBRANCE, "Vibrance", vibrance, kToneMin, kToneMax );

	// -- Light, in Lumetri's order --
	AddRangedParam( PT_EXPOSURE, "Exposure", exposure, kExposureMin, kExposureMax );
	AddRangedParam( PT_CONTRAST, "Contrast", contrast, kToneMin, kToneMax );
	AddRangedParam( PT_HIGHLIGHTS, "Highlights", highlights, kToneMin, kToneMax );
	AddRangedParam( PT_SHADOWS, "Shadows", shadows, kToneMin, kToneMax );
	AddRangedParam( PT_WHITES, "Whites", whites, kToneMin, kToneMax );
	AddRangedParam( PT_BLACKS, "Blacks", blacks, kToneMin, kToneMax );

	// -- The LED processor's own two controls, which Lumetri has no equivalent of --
	AddRangedParam( PT_GAMMA, "Gamma", gamma, kGammaMin, kGammaMax );
	AddRangedParam( PT_GAIN_R, "R Gain", gainR, kGainMin, kGainMax );
	AddRangedParam( PT_GAIN_G, "G Gain", gainG, kGainMin, kGainMax );
	AddRangedParam( PT_GAIN_B, "B Gain", gainB, kGainMin, kGainMax );

	// -- Output --
	AddRangedParam( PT_MIX, "Mix", mix, kMixMin, kMixMax );

	SetParamInfo( PT_DITHER, "Dither", FF_TYPE_BOOLEAN, dither );
	SetParamInfo( PT_BYPASS, "Bypass", FF_TYPE_BOOLEAN, bypass );

	static int nextInstanceId = 1;
	instanceId                = nextInstanceId++;
	char buf[ 96 ];
	std::snprintf( buf, sizeof( buf ), "ColorGrade: created instance #%d", instanceId );
	FFGLLog::LogToHost( buf );
}

ColorGradePlugin::~ColorGradePlugin()
{
	// Paired with the creation log above: an instance created and destroyed in
	// the same instant never reached InitGL, which is what the SDK does when a
	// parameter setter returns FF_FAIL.
	char buf[ 96 ];
	std::snprintf( buf, sizeof( buf ), "ColorGrade: destroyed instance #%d", instanceId );
	FFGLLog::LogToHost( buf );
}

FFResult ColorGradePlugin::InitGL( const FFGLViewportStruct* vp )
{
	std::string vertexSource   = kGLSLVersion + LoadShaderFile( "colorgrade.vert" );
	std::string fragmentSource = kGLSLVersion + LoadShaderFile( "colorgrade.frag" );

	// Logged unconditionally (once per instance load, so it costs nothing).
	// Without it an InitGL failure is completely invisible: Resolume just
	// silently never calls ProcessOpenGL, and quad.Initialise() in particular
	// reports nothing at all on failure.
	{
		char buf[ 256 ];
		std::snprintf( buf, sizeof( buf ), "ColorGrade: InitGL -- vert %zu bytes, frag %zu bytes, viewport %ux%u",
		               vertexSource.size(), fragmentSource.size(),
		               vp ? vp->width : 0u, vp ? vp->height : 0u );
		FFGLLog::LogToHost( buf );
	}

	if( !shader.Compile( vertexSource.c_str(), fragmentSource.c_str() ) )
	{
		FFGLLog::LogToHost( "ColorGrade: InitGL FAILED -- shader compile/link" );
		DeInitGL();
		return FF_FAIL;
	}
	if( !quad.Initialise() )
	{
		FFGLLog::LogToHost( "ColorGrade: InitGL FAILED -- screen quad init" );
		DeInitGL();
		return FF_FAIL;
	}

	FFGLLog::LogToHost( "ColorGrade: InitGL OK" );
	return CFFGLPlugin::InitGL( vp );
}

FFResult ColorGradePlugin::ProcessOpenGL( ProcessOpenGLStruct* pGL )
{
	if( !loggedProcessEntry )
	{
		loggedProcessEntry = true;
		char buf[ 256 ];
		std::snprintf( buf, sizeof( buf ), "ColorGrade: ProcessOpenGL entered -- numInputTextures %d, viewport %ux%u",
		               pGL ? static_cast< int >( pGL->numInputTextures ) : -1,
		               currentViewport.width, currentViewport.height );
		FFGLLog::LogToHost( buf );
	}

	if( pGL->numInputTextures < 1 || pGL->inputTextures[ 0 ] == nullptr )
		return FF_FAIL;

	const FFGLTextureStruct& inputTexture = *pGL->inputTextures[ 0 ];

	ScopedShaderBinding     shaderBinding( shader.GetGLID() );
	ScopedSamplerActivation activateSampler( 0 );
	Scoped2DTextureBinding  textureBinding( inputTexture.Handle );

	shader.Set( "InputTexture", 0 );
	FFGLTexCoords maxUV = GetMaxGLTexCoords( inputTexture );
	shader.Set( "MaxUV", maxUV.s, maxUV.t );

	// The panel works in per cent; the shader works in multipliers.
	shader.Set( "Gain", gainR / 100.0f, gainG / 100.0f, gainB / 100.0f );
	shader.Set( "Exposure", exposure );
	shader.Set( "Contrast", contrast );
	shader.Set( "Highlights", highlights );
	shader.Set( "Shadows", shadows );
	shader.Set( "Whites", whites );
	shader.Set( "Blacks", blacks );
	shader.Set( "Gamma", gamma );
	shader.Set( "Vibrance", vibrance );
	shader.Set( "Saturation", saturation / 100.0f );
	shader.Set( "Mix", mix / 100.0f );
	shader.Set( "DitherOn", dither ? 1.0f : 0.0f );
	shader.Set( "BypassOn", bypass ? 1.0f : 0.0f );

	if( !loggedFirstRender )
	{
		loggedFirstRender = true;
		char buf[ 512 ];
		std::snprintf( buf, sizeof( buf ),
		               "ColorGrade: first render -- tex %ux%u (hw %ux%u), maxUV %.3f,%.3f | sat %.1f vib %.1f exp %.2f con %.1f hi %.1f sh %.1f wh %.1f bl %.1f gam %.2f gain %.0f/%.0f/%.0f mix %.0f",
		               inputTexture.Width, inputTexture.Height, inputTexture.HardwareWidth, inputTexture.HardwareHeight,
		               maxUV.s, maxUV.t,
		               saturation, vibrance, exposure, contrast, highlights, shadows, whites, blacks,
		               gamma, gainR, gainG, gainB, mix );
		FFGLLog::LogToHost( buf );
	}

	quad.Draw();

	return FF_SUCCESS;
}

FFResult ColorGradePlugin::DeInitGL()
{
	shader.FreeGLResources();
	quad.Release();

	return FF_SUCCESS;
}

FFResult ColorGradePlugin::SetFloatParameter( unsigned int dwIndex, float value )
{
	// Every value below arrives in REAL UNITS, already inside the declared
	// range -- no Normalize/Denormalize anywhere. See AddRangedParam.
	switch( dwIndex )
	{
	case PT_SATURATION:
		saturation = value;
		break;
	case PT_VIBRANCE:
		vibrance = value;
		break;

	case PT_EXPOSURE:
		exposure = value;
		break;
	case PT_CONTRAST:
		contrast = value;
		break;
	case PT_HIGHLIGHTS:
		highlights = value;
		break;
	case PT_SHADOWS:
		shadows = value;
		break;
	case PT_WHITES:
		whites = value;
		break;
	case PT_BLACKS:
		blacks = value;
		break;

	case PT_GAMMA:
		// The one value the shader cannot survive at zero, and the only place a
		// stale composition from the normalised build could still deliver one.
		gamma = std::max( value, 0.01f );
		break;
	case PT_GAIN_R:
		gainR = value;
		break;
	case PT_GAIN_G:
		gainG = value;
		break;
	case PT_GAIN_B:
		gainB = value;
		break;

	case PT_MIX:
		mix = std::min( std::max( value, kMixMin ), kMixMax );
		break;
	case PT_DITHER:
		dither = value != 0.0f;
		break;
	case PT_BYPASS:
		bypass = value != 0.0f;
		break;

	default:
	{
		// NEVER return FF_FAIL for an unknown index. The SDK's instantiateGL
		// pushes every parameter's default into a freshly built instance
		// *before* calling InitGL, and deletes the whole instance the moment any
		// setter returns FF_FAIL -- so a single unexpected index silently means
		// the effect is never initialised and never renders, with nothing logged
		// anywhere. Log and carry on instead.
		char buf[ 128 ];
		std::snprintf( buf, sizeof( buf ), "ColorGrade: ignoring unknown float param index %u", dwIndex );
		FFGLLog::LogToHost( buf );
		break;
	}
	}

	return FF_SUCCESS;
}

FFResult ColorGradePlugin::SetTextParameter( unsigned int index, const char* /*value*/ )
{
	// ColorGrade has no text parameters, but the host may still address one
	// (e.g. a stale index from a composition saved by an older build). Same
	// reasoning as above: never fail, or the instance gets deleted.
	char buf[ 128 ];
	std::snprintf( buf, sizeof( buf ), "ColorGrade: ignoring unknown text param index %u", index );
	FFGLLog::LogToHost( buf );
	return FF_SUCCESS;
}

float ColorGradePlugin::GetFloatParameter( unsigned int index )
{
	// Real units out, same as they came in.
	switch( index )
	{
	case PT_SATURATION:
		return saturation;
	case PT_VIBRANCE:
		return vibrance;

	case PT_EXPOSURE:
		return exposure;
	case PT_CONTRAST:
		return contrast;
	case PT_HIGHLIGHTS:
		return highlights;
	case PT_SHADOWS:
		return shadows;
	case PT_WHITES:
		return whites;
	case PT_BLACKS:
		return blacks;

	case PT_GAMMA:
		return gamma;
	case PT_GAIN_R:
		return gainR;
	case PT_GAIN_G:
		return gainG;
	case PT_GAIN_B:
		return gainB;

	case PT_MIX:
		return mix;
	case PT_DITHER:
		return dither ? 1.0f : 0.0f;
	case PT_BYPASS:
		return bypass ? 1.0f : 0.0f;
	}

	return 0.0f;
}
