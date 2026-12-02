// How expensive is ColorGrade per frame, offscreen, with no Resolume.
//
// Answers the only question that matters on a show machine: what fraction of a
// frame does one instance of this effect cost, and where does that cost go.
// Same CGL 4.1 core context, same 8-bit FBO and same full-screen quad the
// plugin draws, at real canvas sizes.
//
//   c++ -std=c++17 -O2 -o /tmp/cg_bench tools/bench.cpp -framework OpenGL
//   /tmp/cg_bench [shaderDir]
//
// Reported numbers are the MEDIAN of many timed draws after a warm-up, not a
// mean: a GPU under a window server produces occasional long frames that drag a
// mean around and say nothing about the steady state.
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace
{
std::string Slurp( const std::string& path )
{
	FILE* f = std::fopen( path.c_str(), "rb" );
	if( !f )
	{
		std::fprintf( stderr, "cannot open %s\n", path.c_str() );
		std::exit( 1 );
	}
	std::fseek( f, 0, SEEK_END );
	long n = std::ftell( f );
	std::fseek( f, 0, SEEK_SET );
	std::string s( (size_t)n, '\0' );
	std::fread( &s[ 0 ], 1, (size_t)n, f );
	std::fclose( f );
	return s;
}

GLuint Compile( GLenum type, const std::string& src )
{
	const std::string full = "#version 410 core\n" + src;
	const char*       cstr = full.c_str();
	GLuint            sh   = glCreateShader( type );
	glShaderSource( sh, 1, &cstr, nullptr );
	glCompileShader( sh );
	GLint ok = 0;
	glGetShaderiv( sh, GL_COMPILE_STATUS, &ok );
	if( !ok )
	{
		char    log[ 8192 ];
		GLsizei len = 0;
		glGetShaderInfoLog( sh, sizeof( log ), &len, log );
		std::fprintf( stderr, "compile failed:\n%s\n", log );
		std::exit( 1 );
	}
	return sh;
}

GLuint Link( const std::string& vsrc, const std::string& fsrc )
{
	GLuint prog = glCreateProgram();
	glAttachShader( prog, Compile( GL_VERTEX_SHADER, vsrc ) );
	glAttachShader( prog, Compile( GL_FRAGMENT_SHADER, fsrc ) );
	glBindAttribLocation( prog, 0, "vPosition" );
	glBindAttribLocation( prog, 1, "vUV" );
	glLinkProgram( prog );
	GLint linked = 0;
	glGetProgramiv( prog, GL_LINK_STATUS, &linked );
	if( !linked )
	{
		char    log[ 8192 ];
		GLsizei len = 0;
		glGetProgramInfoLog( prog, sizeof( log ), &len, log );
		std::fprintf( stderr, "link failed:\n%s\n", log );
		std::exit( 1 );
	}
	return prog;
}

// The cheapest possible effect: one texture fetch and a write. Everything this
// plugin costs is measured ON TOP of this, because a host that runs any effect
// at all pays for this much.
const char* kPassthroughFrag =
	"uniform sampler2D InputTexture;\n"
	"uniform vec2 MaxUV;\n"
	"in vec2 uv;\n"
	"out vec4 fragColor;\n"
	"void main() { fragColor = texture( InputTexture, uv * MaxUV ); }\n";

struct Setting
{
	const char* name;
	float       saturation, vibrance, exposure, contrast;
	float       highlights, shadows, whites, blacks;
	float       gamma, gainR, gainG, gainB, mix;
	float       dither, bypass;
};

double TimeProgram( GLuint prog, const Setting& s, int frames, GLuint fbo[ 2 ], GLuint tex[ 2 ] )
{
	glUseProgram( prog );
	glUniform1i( glGetUniformLocation( prog, "InputTexture" ), 0 );
	glUniform2f( glGetUniformLocation( prog, "MaxUV" ), 1.0f, 1.0f );
	glUniform3f( glGetUniformLocation( prog, "Gain" ), s.gainR, s.gainG, s.gainB );
	glUniform1f( glGetUniformLocation( prog, "Exposure" ), s.exposure );
	glUniform1f( glGetUniformLocation( prog, "Contrast" ), s.contrast );
	glUniform1f( glGetUniformLocation( prog, "Highlights" ), s.highlights );
	glUniform1f( glGetUniformLocation( prog, "Shadows" ), s.shadows );
	glUniform1f( glGetUniformLocation( prog, "Whites" ), s.whites );
	glUniform1f( glGetUniformLocation( prog, "Blacks" ), s.blacks );
	glUniform1f( glGetUniformLocation( prog, "Gamma" ), s.gamma );
	glUniform1f( glGetUniformLocation( prog, "Vibrance" ), s.vibrance );
	glUniform1f( glGetUniformLocation( prog, "Saturation" ), s.saturation );
	glUniform1f( glGetUniformLocation( prog, "Mix" ), s.mix );
	glUniform1f( glGetUniformLocation( prog, "DitherOn" ), s.dither );
	glUniform1f( glGetUniformLocation( prog, "BypassOn" ), s.bypass );

	// PING-PONG between two targets, each draw reading what the previous one
	// wrote. Without that dependency an Apple GPU discards the work entirely:
	// it is a tile-based deferred renderer, so fifty identical opaque
	// full-screen quads into the same attachment are hidden-surface-removed
	// down to one, and the tool reports ~0.01 ms for a 4K grade -- about 230
	// gigapixels a second, which is the giveaway. Ping-ponging is also exactly
	// what Resolume does with a stack of effects, so this is the realistic
	// case rather than a trick to defeat the optimiser.
	auto DrawOnce = [ & ]( int i ) {
		glBindFramebuffer( GL_FRAMEBUFFER, fbo[ i & 1 ] );
		glBindTexture( GL_TEXTURE_2D, tex[ ( i + 1 ) & 1 ] );
		glDrawArrays( GL_TRIANGLES, 0, 6 );
	};

	// Warm-up: the first draws pay for shader upload and texture residency.
	for( int i = 0; i < 20; ++i )
		DrawOnce( i );
	glFinish();

	// BATCHED, and that is not a detail either. One full-screen draw finishes
	// faster than a single CPU<->GPU sync costs, so timing one draw between two
	// glFinish() calls measures the sync and nothing else -- the first version
	// of this tool did that and reported the full grade as *faster* than a bare
	// texture copy. Issue a batch, sync once, divide.
	const int             kBatch = 50;
	std::vector< double > ms;
	ms.reserve( frames / kBatch + 1 );
	for( int i = 0; i < frames; i += kBatch )
	{
		const auto t0 = std::chrono::steady_clock::now();
		for( int j = 0; j < kBatch; ++j )
			DrawOnce( i + j );
		glFinish();
		const auto t1 = std::chrono::steady_clock::now();
		ms.push_back( std::chrono::duration< double, std::milli >( t1 - t0 ).count() / kBatch );
	}
	std::sort( ms.begin(), ms.end() );
	return ms[ ms.size() / 2 ];
}
}// namespace

int main( int argc, char** argv )
{
	const std::string shaderDir = ( argc > 1 ) ? argv[ 1 ] : "shaders";

	CGLPixelFormatAttribute attrs[] = {
		kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_GL4_Core,
		kCGLPFAAccelerated,
		kCGLPFAColorSize, (CGLPixelFormatAttribute)24,
		kCGLPFAAlphaSize, (CGLPixelFormatAttribute)8,
		(CGLPixelFormatAttribute)0
	};
	CGLPixelFormatObj pix;
	GLint             npix;
	CGLChoosePixelFormat( attrs, &pix, &npix );
	CGLContextObj ctx;
	CGLCreateContext( pix, nullptr, &ctx );
	CGLSetCurrentContext( ctx );

	std::printf( "GPU: %s\n\n", glGetString( GL_RENDERER ) );

	const std::string vsrc  = Slurp( shaderDir + "/colorgrade.vert" );
	GLuint            prog  = Link( vsrc, Slurp( shaderDir + "/colorgrade.frag" ) );
	GLuint            plain = Link( vsrc, kPassthroughFrag );

	const float verts[] = {
		-1, -1, 0, 0, 0, 1, -1, 0, 1, 0, -1, 1, 0, 0, 1,
		-1, 1, 0, 0, 1, 1, -1, 0, 1, 0, 1, 1, 0, 1, 1
	};
	GLuint vao = 0, vbo = 0;
	glGenVertexArrays( 1, &vao );
	glBindVertexArray( vao );
	glGenBuffers( 1, &vbo );
	glBindBuffer( GL_ARRAY_BUFFER, vbo );
	glBufferData( GL_ARRAY_BUFFER, sizeof( verts ), verts, GL_STATIC_DRAW );
	glEnableVertexAttribArray( 0 );
	glVertexAttribPointer( 0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof( float ), (void*)0 );
	glEnableVertexAttribArray( 1 );
	glVertexAttribPointer( 1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof( float ), (void*)( 3 * sizeof( float ) ) );

	const Setting neutral  = { "neutral (every slider untouched)", 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 0 };
	const Setting bypassed = { "bypass on", 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1 };
	const Setting noDither = { "neutral, dither off", 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 0, 0 };
	const Setting toneOnly = { "exposure + contrast only", 1, 0, 0.7f, 45, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 0 };
	const Setting zones    = { "the four tone zones only", 1, 0, 0, 0, -30, 25, 15, -20, 1, 1, 1, 1, 1, 1, 0 };
	const Setting everything = { "every control in use", 1.3f, 40, 0.7f, 45, -30, 25, 15, -20, 1.2f, 1.1f, 0.95f, 1.3f, 0.85f, 1, 0 };
	// The same grade with dither off, so the difference between these two IS
	// the dither's cost. Measuring dither against a NEUTRAL frame stopped
	// working once neutral gained its early out.
	const Setting everythingNoDither = { "  ...the same, dither off", 1.3f, 40, 0.7f, 45, -30, 25, 15, -20, 1.2f, 1.1f, 0.95f, 1.3f, 0.85f, 0, 0 };

	struct Res { const char* name; int w, h; };
	const Res sizes[] = { { "1536x1024 (your canvas)", 1536, 1024 },
	                      { "1920x1080", 1920, 1080 },
	                      { "3840x2160", 3840, 2160 } };

	for( const Res& r : sizes )
	{
		GLuint tex[ 2 ] = { 0, 0 }, fbo[ 2 ] = { 0, 0 };
		std::vector< unsigned char > pixels( (size_t)r.w * r.h * 4 );
		for( size_t i = 0; i < pixels.size(); ++i )
			pixels[ i ] = (unsigned char)( i * 37 );// anything non-uniform

		for( int i = 0; i < 2; ++i )
		{
			glGenTextures( 1, &tex[ i ] );
			glBindTexture( GL_TEXTURE_2D, tex[ i ] );
			glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST );
			glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST );
			glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
			glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
			glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, r.w, r.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data() );

			glGenFramebuffers( 1, &fbo[ i ] );
			glBindFramebuffer( GL_FRAMEBUFFER, fbo[ i ] );
			glFramebufferTexture2D( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[ i ], 0 );
		}
		glViewport( 0, 0, r.w, r.h );
		glDisable( GL_BLEND );
		glActiveTexture( GL_TEXTURE0 );

		const int frames = ( r.w > 2000 ) ? 500 : 2000;
		std::printf( "%s\n", r.name );

		const double mpx  = r.w * r.h / 1.0e6;
		const double base = TimeProgram( plain, neutral, frames, fbo, tex );
		std::printf( "  %-34s %7.3f ms            (a bare texture copy)\n", "passthrough baseline", base );

		for( const Setting* s : { &bypassed, &neutral, &toneOnly, &zones, &everything, &everythingNoDither } )
		{
			const double t = TimeProgram( prog, *s, frames, fbo, tex );
			std::printf( "  %-34s %7.3f ms  %+7.3f over baseline  %5.2f%% of a 60fps frame  %6.3f ms/Mpx\n",
			             s->name, t, t - base, 100.0 * t / 16.667, t / mpx );
		}
		std::printf( "\n" );

		glDeleteFramebuffers( 2, fbo );
		glDeleteTextures( 2, tex );
	}

	CGLSetCurrentContext( NULL );
	CGLDestroyContext( ctx );
	CGLDestroyPixelFormat( pix );
	return 0;
}
