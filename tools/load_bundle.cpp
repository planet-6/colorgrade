// Naloži IZDELAN ColorGrade.bundle tako, kot ga naloži Resolume: dlopen,
// plugMain, FF_INSTANTIATE_GL, FF_PROCESS_OPENGL. Brez Resolume in brez okna.
//
//   c++ -std=c++17 -O2 -o /tmp/cg_load_bundle tools/load_bundle.cpp -framework OpenGL
//   /tmp/cg_load_bundle build-release/ColorGrade.bundle
//
// Ostali testi preverjajo izvorno kodo in shaderje iz mape shaders/. Ta edini
// preveri to, kar dobi uporabnik: da se binarna datoteka v bundlu naloži, da
// najde shaderje v lastnem Contents/Resources (ne v izvorni mapi na tem
// računalniku), da InitGL uspe in da obdelava sličic ne pušča GL napak.
// Za rezino x86_64 ga zgradi univerzalno in zaženi z `arch -x86_64`.
//
// Preverja:
//   1. ime, tip in število parametrov (15), kot jih vidi gostitelj
//   2. FF_INSTANTIATE_GL uspe, v logu je "InitGL OK" in nobenega "FAILED"
//      ali "cannot open"
//   3. privzeto + Dither off: izhod je bit za bitom enak vhodu
//   4. Exposure +1: srednja siva (118) se opazno posvetli
//   5. Bypass + Exposure +1: izhod je bit za bitom enak vhodu
//   6. privzeto (Dither on): odstopanje največ 1 nivo
//   po vsaki sličici: plugMain vrne FF_SUCCESS in glGetError() == GL_NO_ERROR

#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>
#include <dlfcn.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{
// Minimalni del FFGL vmesnika (vendor/ffgl/source/lib/ffgl/FFGL.h), prepisan
// namenoma: gostitelj ne sme deliti kode z vtičnikom, sicer test ne pove nič.
typedef uint32_t FFUInt32;
typedef union
{
	FFUInt32 UIntValue;
	void* PointerValue;
} FFMixed;
typedef FFMixed ( *PlugMainFn )( FFUInt32, FFMixed, void* );
typedef void ( *LogFn )( char* );
typedef void ( *SetLogCallbackFn )( LogFn );

struct PluginInfoStruct
{
	FFUInt32 APIMajorVersion;
	FFUInt32 APIMinorVersion;
	char PluginUniqueID[ 4 ];
	char PluginName[ 16 ];
	FFUInt32 PluginType;
};
struct SetParameterStruct
{
	FFUInt32 ParameterNumber;
	FFMixed NewParameterValue;
};
struct FFGLViewportStruct
{
	GLuint x, y, width, height;
};
struct FFGLTextureStruct
{
	FFUInt32 Width, Height;
	FFUInt32 HardwareWidth, HardwareHeight;
	GLuint Handle;
};
struct ProcessOpenGLStruct
{
	FFUInt32 numInputTextures;
	FFGLTextureStruct** inputTextures;
	GLuint HostFBO;
};

const FFUInt32 FF_GET_INFO           = 0;
const FFUInt32 FF_DEINITIALISE       = 2;
const FFUInt32 FF_GET_NUM_PARAMETERS = 4;
const FFUInt32 FF_SET_PARAMETER      = 8;
const FFUInt32 FF_PROCESS_OPENGL     = 17;
const FFUInt32 FF_INSTANTIATE_GL     = 18;
const FFUInt32 FF_DEINSTANTIATE_GL   = 19;
const FFUInt32 FF_INITIALISE_V2      = 34;
const FFUInt32 FF_SUCCESS            = 0;
const FFUInt32 FF_FAIL               = 0xFFFFFFFF;
const FFUInt32 FF_EFFECT             = 0;

// Indeksi parametrov (src/ColorGradePlugin.cpp, vrstni red je fiksen).
const FFUInt32 PT_EXPOSURE = 2;
const FFUInt32 PT_DITHER   = 13;
const FFUInt32 PT_BYPASS   = 14;

const int kWidth  = 256;
const int kHeight = 4;
const int kFrames = 8;

std::string g_log;
int g_failures = 0;

void OnLog( char* msg )
{
	g_log += msg;
	g_log += "\n";
}

void Check( bool ok, const char* what )
{
	std::printf( "  %-58s %s\n", what, ok ? "ok" : "FAIL" );
	if( !ok )
		++g_failures;
}

PlugMainFn g_plugMain = nullptr;

FFMixed Call( FFUInt32 code, FFMixed in, void* instance )
{
	return g_plugMain( code, in, instance );
}

FFMixed U( FFUInt32 v )
{
	FFMixed m;
	m.PointerValue = nullptr;
	m.UIntValue    = v;
	return m;
}

FFMixed P( void* p )
{
	FFMixed m;
	m.PointerValue = p;
	return m;
}

bool SetParam( void* instance, FFUInt32 index, float value )
{
	SetParameterStruct s;
	s.NewParameterValue.PointerValue = nullptr;
	s.ParameterNumber                = index;
	std::memcpy( &s.NewParameterValue.UIntValue, &value, sizeof( float ) );
	return Call( FF_SET_PARAMETER, P( &s ), instance ).UIntValue == FF_SUCCESS;
}

// Vhodna slika: vrstica 0 sivinska rampa 0..255, 1 rdeča, 2 zelena, 3 mešane
// barve. Vse neprosojno, da je premultiplied vprašanje tu trivialno.
std::vector< uint8_t > MakeInput()
{
	std::vector< uint8_t > px( kWidth * kHeight * 4 );
	for( int y = 0; y < kHeight; ++y )
		for( int x = 0; x < kWidth; ++x )
		{
			uint8_t* p = &px[ ( y * kWidth + x ) * 4 ];
			const uint8_t v = static_cast< uint8_t >( x );
			switch( y )
			{
			case 0: p[ 0 ] = v; p[ 1 ] = v; p[ 2 ] = v; break;
			case 1: p[ 0 ] = v; p[ 1 ] = 0; p[ 2 ] = 0; break;
			case 2: p[ 0 ] = 0; p[ 1 ] = v; p[ 2 ] = 0; break;
			default: p[ 0 ] = v; p[ 1 ] = static_cast< uint8_t >( 255 - v ); p[ 2 ] = static_cast< uint8_t >( ( v * 7 ) & 255 ); break;
			}
			p[ 3 ] = 255;
		}
	return px;
}

struct Frame
{
	bool callsOk = true;
	bool glOk    = true;
	std::vector< uint8_t > pixels;
};

// Obdela kFrames sličic z enakimi parametri in vrne zadnjo.
Frame Process( void* instance, GLuint fbo, FFGLTextureStruct* input )
{
	Frame f;
	FFGLTextureStruct* inputs[ 1 ] = { input };
	ProcessOpenGLStruct pgl;
	pgl.numInputTextures = 1;
	pgl.inputTextures    = inputs;
	pgl.HostFBO          = fbo;
	for( int i = 0; i < kFrames; ++i )
	{
		glBindFramebuffer( GL_FRAMEBUFFER, fbo );
		glViewport( 0, 0, kWidth, kHeight );
		glClearColor( 0, 0, 0, 0 );
		glClear( GL_COLOR_BUFFER_BIT );
		if( Call( FF_PROCESS_OPENGL, P( &pgl ), instance ).UIntValue != FF_SUCCESS )
			f.callsOk = false;
		if( glGetError() != GL_NO_ERROR )
			f.glOk = false;
	}
	f.pixels.resize( kWidth * kHeight * 4 );
	glReadPixels( 0, 0, kWidth, kHeight, GL_RGBA, GL_UNSIGNED_BYTE, f.pixels.data() );
	if( glGetError() != GL_NO_ERROR )
		f.glOk = false;
	return f;
}

int MaxDiff( const std::vector< uint8_t >& a, const std::vector< uint8_t >& b )
{
	int worst = 0;
	for( size_t i = 0; i < a.size(); ++i )
	{
		const int d = std::abs( int( a[ i ] ) - int( b[ i ] ) );
		if( d > worst )
			worst = d;
	}
	return worst;
}
}// namespace

int main( int argc, char** argv )
{
	if( argc < 2 )
	{
		std::fprintf( stderr, "usage: load_bundle <path/to/ColorGrade.bundle>\n" );
		return 2;
	}
	std::string bundle = argv[ 1 ];
	while( !bundle.empty() && bundle.back() == '/' )
		bundle.pop_back();
	std::string name = bundle.substr( bundle.rfind( '/' ) + 1 );
	name             = name.substr( 0, name.rfind( ".bundle" ) );
	const std::string binary = bundle + "/Contents/MacOS/" + name;

#if defined( __arm64__ )
	std::printf( "load_bundle (arm64): %s\n", binary.c_str() );
#else
	std::printf( "load_bundle (x86_64): %s\n", binary.c_str() );
#endif

	void* lib = dlopen( binary.c_str(), RTLD_NOW | RTLD_LOCAL );
	if( !lib )
	{
		std::printf( "  dlopen failed: %s\nLOAD FAILED\n", dlerror() );
		return 1;
	}
	g_plugMain = reinterpret_cast< PlugMainFn >( dlsym( lib, "plugMain" ) );
	Check( g_plugMain != nullptr, "plugMain exported" );
	if( !g_plugMain )
		return 1;
	if( auto setLog = reinterpret_cast< SetLogCallbackFn >( dlsym( lib, "SetLogCallback" ) ) )
		setLog( OnLog );

	// 1. Kaj vidi gostitelj, še preden obstaja GL kontekst.
	const PluginInfoStruct* info = static_cast< const PluginInfoStruct* >( Call( FF_GET_INFO, U( 0 ), nullptr ).PointerValue );
	const std::string pluginName = info ? std::string( info->PluginName, strnlen( info->PluginName, 16 ) ) : "";
	Check( info && pluginName == "Color Grade", "plugin name is \"Color Grade\"" );
	Check( info && info->PluginType == FF_EFFECT, "plugin type is FF_EFFECT" );
	Check( Call( FF_INITIALISE_V2, U( 0 ), nullptr ).UIntValue == FF_SUCCESS, "FF_INITIALISE_V2" );
	Check( Call( FF_GET_NUM_PARAMETERS, U( 0 ), nullptr ).UIntValue == 15, "15 parameters" );

	// Brezglavi GL 4.1 core kontekst, kot v tools/render.cpp.
	CGLPixelFormatAttribute attrs[] = {
		kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_GL4_Core,
		kCGLPFAAccelerated,
		kCGLPFAColorSize, (CGLPixelFormatAttribute)24,
		kCGLPFAAlphaSize, (CGLPixelFormatAttribute)8,
		(CGLPixelFormatAttribute)0
	};
	CGLPixelFormatObj pix  = nullptr;
	GLint             npix = 0;
	CGLContextObj     ctx  = nullptr;
	if( CGLChoosePixelFormat( attrs, &pix, &npix ) != kCGLNoError || !pix ||
	    CGLCreateContext( pix, nullptr, &ctx ) != kCGLNoError )
	{
		std::printf( "  cannot create a GL 4.1 core context\nLOAD FAILED\n" );
		return 1;
	}
	CGLDestroyPixelFormat( pix );
	CGLSetCurrentContext( ctx );

	const std::vector< uint8_t > inputPixels = MakeInput();
	GLuint inTex = 0, outTex = 0, fbo = 0;
	glGenTextures( 1, &inTex );
	glBindTexture( GL_TEXTURE_2D, inTex );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST );
	glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, kWidth, kHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, inputPixels.data() );
	glGenTextures( 1, &outTex );
	glBindTexture( GL_TEXTURE_2D, outTex );
	glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, kWidth, kHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr );
	glBindTexture( GL_TEXTURE_2D, 0 );
	glGenFramebuffers( 1, &fbo );
	glBindFramebuffer( GL_FRAMEBUFFER, fbo );
	glFramebufferTexture2D( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, outTex, 0 );
	Check( glCheckFramebufferStatus( GL_FRAMEBUFFER ) == GL_FRAMEBUFFER_COMPLETE && glGetError() == GL_NO_ERROR,
	       "host FBO complete, no GL error" );

	// 2. Instanca: tu se preberejo shaderji in prevede program.
	FFGLViewportStruct vp = { 0, 0, (GLuint)kWidth, (GLuint)kHeight };
	void* instance        = Call( FF_INSTANTIATE_GL, P( &vp ), nullptr ).PointerValue;
	const bool instOk     = instance != nullptr && instance != reinterpret_cast< void* >( (uintptr_t)FF_FAIL );
	Check( instOk, "FF_INSTANTIATE_GL returns an instance" );
	Check( g_log.find( "InitGL OK" ) != std::string::npos, "log says InitGL OK" );
	Check( g_log.find( "FAILED" ) == std::string::npos && g_log.find( "cannot open" ) == std::string::npos,
	       "log has no FAILED / cannot open" );
	if( !instOk )
	{
		std::printf( "--- plugin log ---\n%s------------------\nLOAD FAILED\n", g_log.c_str() );
		return 1;
	}

	FFGLTextureStruct input = { (FFUInt32)kWidth, (FFUInt32)kHeight, (FFUInt32)kWidth, (FFUInt32)kHeight, inTex };

	// 3. Privzeto, Dither off: bit za bitom enako.
	Check( SetParam( instance, PT_DITHER, 0.0f ), "set Dither off" );
	Frame f = Process( instance, fbo, &input );
	Check( f.callsOk && f.glOk, "defaults, dither off: FF_SUCCESS, no GL error" );
	Check( MaxDiff( f.pixels, inputPixels ) == 0, "defaults, dither off: output == input (bit-exact)" );

	// 4. Exposure +1: srednja siva 118 (0.18 linearno) gre proti ~161.
	Check( SetParam( instance, PT_EXPOSURE, 1.0f ), "set Exposure +1" );
	f = Process( instance, fbo, &input );
	const int grey118 = f.pixels[ 118 * 4 ];
	char buf[ 96 ];
	std::snprintf( buf, sizeof( buf ), "exposure +1: grey 118 -> %d (expect > 150)", grey118 );
	Check( f.callsOk && f.glOk && grey118 > 150, buf );

	// 5. Bypass: bit za bitom enako, tudi z nastavljeno ekspozicijo.
	Check( SetParam( instance, PT_BYPASS, 1.0f ), "set Bypass on" );
	f = Process( instance, fbo, &input );
	Check( f.callsOk && f.glOk && MaxDiff( f.pixels, inputPixels ) == 0, "bypass: output == input (bit-exact)" );

	// 6. Privzeto z Dither on: največ 1 nivo.
	SetParam( instance, PT_BYPASS, 0.0f );
	SetParam( instance, PT_EXPOSURE, 0.0f );
	Check( SetParam( instance, PT_DITHER, 1.0f ), "set Dither on" );
	f = Process( instance, fbo, &input );
	Check( f.callsOk && f.glOk && MaxDiff( f.pixels, inputPixels ) <= 1, "defaults, dither on: within 1 level" );

	Check( Call( FF_DEINSTANTIATE_GL, U( 0 ), instance ).UIntValue == FF_SUCCESS && glGetError() == GL_NO_ERROR,
	       "FF_DEINSTANTIATE_GL, no GL error" );
	Call( FF_DEINITIALISE, U( 0 ), nullptr );

	glDeleteFramebuffers( 1, &fbo );
	glDeleteTextures( 1, &inTex );
	glDeleteTextures( 1, &outTex );
	CGLSetCurrentContext( nullptr );
	CGLDestroyContext( ctx );

	if( g_failures )
	{
		std::printf( "--- plugin log ---\n%s------------------\nLOAD FAILED (%d)\n", g_log.c_str(), g_failures );
		return 1;
	}
	std::printf( "LOAD PASSED\n" );
	return 0;
}
