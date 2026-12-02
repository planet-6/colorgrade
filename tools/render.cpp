// Render the real ColorGrade shader offscreen -- no Resolume, no window -- and
// write the result out as raw RGBA8 so a Python script can measure it.
//
//   c++ -std=c++17 -O2 -o /tmp/cg_render tools/render.cpp -framework OpenGL
//   CG_EXPOSURE=1.0 /tmp/cg_render in.raw 64 64 out.raw
//
// Every parameter comes from an environment variable, in the SHADER's units
// (Gain/Saturation/Mix as multipliers, everything else as the panel prints it),
// so a sweep is a plain shell loop. The panel's per-cent-to-multiplier divide
// lives in the plugin, not here -- this harness tests the shader.

#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace
{
float EnvF( const char* name, float fallback )
{
	const char* v = std::getenv( name );
	return v ? std::atof( v ) : fallback;
}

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
	const std::string full   = "#version 410 core\n" + src;
	const char*       cstr   = full.c_str();
	GLuint            shader = glCreateShader( type );
	glShaderSource( shader, 1, &cstr, nullptr );
	glCompileShader( shader );
	GLint ok = 0;
	glGetShaderiv( shader, GL_COMPILE_STATUS, &ok );
	if( !ok )
	{
		char    log[ 8192 ];
		GLsizei len = 0;
		glGetShaderInfoLog( shader, sizeof( log ), &len, log );
		std::fprintf( stderr, "shader compile failed:\n%s\n", log );
		std::exit( 1 );
	}
	return shader;
}
}// namespace

int main( int argc, char** argv )
{
	if( argc < 5 )
	{
		std::fprintf( stderr, "usage: render <in.raw> <width> <height> <out.raw> [shaderDir]\n" );
		return 1;
	}
	const std::string inPath    = argv[ 1 ];
	const int         width     = std::atoi( argv[ 2 ] );
	const int         height    = std::atoi( argv[ 3 ] );
	const std::string outPath   = argv[ 4 ];
	const std::string shaderDir = ( argc > 5 ) ? argv[ 5 ] : "shaders";

	std::string pixels = Slurp( inPath );
	if( (int)pixels.size() != width * height * 4 )
	{
		std::fprintf( stderr, "input is %zu bytes, expected %d\n", pixels.size(), width * height * 4 );
		return 1;
	}

	CGLPixelFormatAttribute attrs[] = {
		kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_GL4_Core,
		kCGLPFAAccelerated,
		kCGLPFAColorSize, (CGLPixelFormatAttribute)24,
		kCGLPFAAlphaSize, (CGLPixelFormatAttribute)8,
		(CGLPixelFormatAttribute)0
	};
	CGLPixelFormatObj pix;
	GLint             npix;
	if( CGLChoosePixelFormat( attrs, &pix, &npix ) != kCGLNoError )
		return 1;
	CGLContextObj ctx;
	if( CGLCreateContext( pix, nullptr, &ctx ) != kCGLNoError )
		return 1;
	CGLSetCurrentContext( ctx );

	GLuint vs   = Compile( GL_VERTEX_SHADER, Slurp( shaderDir + "/colorgrade.vert" ) );
	GLuint fs   = Compile( GL_FRAGMENT_SHADER, Slurp( shaderDir + "/colorgrade.frag" ) );
	GLuint prog = glCreateProgram();
	glAttachShader( prog, vs );
	glAttachShader( prog, fs );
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
		return 1;
	}

	// Input texture. GL_NEAREST throughout: this harness samples 1:1, and any
	// filtering would blur neighbouring test patches into each other and turn
	// a colour comparison into a lottery.
	GLuint inTex = 0;
	glGenTextures( 1, &inTex );
	glBindTexture( GL_TEXTURE_2D, inTex );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
	glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data() );

	// 8-bit render target on purpose: Resolume's is 8-bit too, and dither and
	// banding only exist at 8 bits. A float FBO here would make the one thing
	// the dither test is looking for impossible to see.
	GLuint colorTex = 0;
	glGenTextures( 1, &colorTex );
	glBindTexture( GL_TEXTURE_2D, colorTex );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST );
	glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr );

	GLuint fbo = 0;
	glGenFramebuffers( 1, &fbo );
	glBindFramebuffer( GL_FRAMEBUFFER, fbo );
	glFramebufferTexture2D( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTex, 0 );
	if( glCheckFramebufferStatus( GL_FRAMEBUFFER ) != GL_FRAMEBUFFER_COMPLETE )
	{
		std::fprintf( stderr, "FBO incomplete\n" );
		return 1;
	}

	// Same two triangles and same attribute layout as ffglex::FFGLScreenQuad.
	const float verts[] = {
		-1, -1, 0, 0, 0,
		 1, -1, 0, 1, 0,
		-1,  1, 0, 0, 1,
		-1,  1, 0, 0, 1,
		 1, -1, 0, 1, 0,
		 1,  1, 0, 1, 1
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

	glViewport( 0, 0, width, height );
	glDisable( GL_BLEND );
	glClearColor( 0, 0, 0, 0 );
	glClear( GL_COLOR_BUFFER_BIT );
	glUseProgram( prog );

	glActiveTexture( GL_TEXTURE0 );
	glBindTexture( GL_TEXTURE_2D, inTex );
	glUniform1i( glGetUniformLocation( prog, "InputTexture" ), 0 );
	glUniform2f( glGetUniformLocation( prog, "MaxUV" ), 1.0f, 1.0f );

	glUniform3f( glGetUniformLocation( prog, "Gain" ),
	             EnvF( "CG_GAIN_R", 1.0f ), EnvF( "CG_GAIN_G", 1.0f ), EnvF( "CG_GAIN_B", 1.0f ) );

	glUniform1f( glGetUniformLocation( prog, "Exposure" ), EnvF( "CG_EXPOSURE", 0.0f ) );
	glUniform1f( glGetUniformLocation( prog, "Contrast" ), EnvF( "CG_CONTRAST", 0.0f ) );
	glUniform1f( glGetUniformLocation( prog, "Highlights" ), EnvF( "CG_HIGHLIGHTS", 0.0f ) );
	glUniform1f( glGetUniformLocation( prog, "Shadows" ), EnvF( "CG_SHADOWS", 0.0f ) );
	glUniform1f( glGetUniformLocation( prog, "Whites" ), EnvF( "CG_WHITES", 0.0f ) );
	glUniform1f( glGetUniformLocation( prog, "Blacks" ), EnvF( "CG_BLACKS", 0.0f ) );
	glUniform1f( glGetUniformLocation( prog, "Gamma" ), EnvF( "CG_GAMMA", 1.0f ) );
	glUniform1f( glGetUniformLocation( prog, "Vibrance" ), EnvF( "CG_VIBRANCE", 0.0f ) );
	glUniform1f( glGetUniformLocation( prog, "Saturation" ), EnvF( "CG_SATURATION", 1.0f ) );
	glUniform1f( glGetUniformLocation( prog, "Mix" ), EnvF( "CG_MIX", 1.0f ) );
	// Dither defaults OFF here, unlike the plugin: a comparison against the
	// reference wants the deterministic result. The dither test switches it on
	// explicitly.
	glUniform1f( glGetUniformLocation( prog, "DitherOn" ), EnvF( "CG_DITHER", 0.0f ) );
	glUniform1f( glGetUniformLocation( prog, "BypassOn" ), EnvF( "CG_BYPASS", 0.0f ) );

	glDrawArrays( GL_TRIANGLES, 0, 6 );
	glFinish();

	std::vector< unsigned char > out( (size_t)width * height * 4 );
	glPixelStorei( GL_PACK_ALIGNMENT, 1 );
	glReadPixels( 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, out.data() );

	FILE* f = std::fopen( outPath.c_str(), "wb" );
	if( !f )
	{
		std::fprintf( stderr, "cannot write %s\n", outPath.c_str() );
		return 1;
	}
	std::fwrite( out.data(), 1, out.size(), f );
	std::fclose( f );

	CGLSetCurrentContext( nullptr );
	CGLDestroyContext( ctx );
	CGLDestroyPixelFormat( pix );
	return 0;
}
