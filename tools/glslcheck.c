// Compile and link the ColorGrade shader pair in a headless GL 4.1 core
// context, with no Resolume and no window.
//
// This is the tool that catches a LINK failure, which is the failure mode with
// no symptom: Resolume reacts to it by silently never calling ProcessOpenGL,
// logging nothing at all, and the effect simply appears to do nothing.
//
//   cc -o /tmp/cg_glslcheck tools/glslcheck.c -framework OpenGL && /tmp/cg_glslcheck
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char* slurp( const char* path )
{
	FILE* f = fopen( path, "rb" );
	if( !f )
	{
		fprintf( stderr, "cannot open %s\n", path );
		exit( 1 );
	}
	fseek( f, 0, SEEK_END );
	long n = ftell( f );
	fseek( f, 0, SEEK_SET );
	char* buf = malloc( (size_t)n + 1 );
	fread( buf, 1, (size_t)n, f );
	buf[ n ] = 0;
	fclose( f );
	return buf;
}

static GLuint compile( GLenum type, const char* src, const char* label )
{
	// The #version line lives in C++, never in the .glsl file -- same as the
	// plugin, so this checks what the plugin actually compiles.
	const char* parts[ 2 ] = { "#version 410 core\n", src };
	GLuint      s          = glCreateShader( type );
	glShaderSource( s, 2, parts, NULL );
	glCompileShader( s );
	GLint ok = 0;
	glGetShaderiv( s, GL_COMPILE_STATUS, &ok );
	char log[ 8192 ];
	GLsizei len = 0;
	glGetShaderInfoLog( s, sizeof( log ), &len, log );
	if( len > 0 )
		printf( "-- %s log --\n%s\n", label, log );
	if( !ok )
	{
		printf( "FAIL: %s did not compile\n", label );
		exit( 1 );
	}
	printf( "PASS  %s compiles\n", label );
	return s;
}

int main( int argc, char** argv )
{
	const char* dir = ( argc > 1 ) ? argv[ 1 ] : "shaders";
	char        vp[ 1024 ], fp[ 1024 ];
	snprintf( vp, sizeof( vp ), "%s/colorgrade.vert", dir );
	snprintf( fp, sizeof( fp ), "%s/colorgrade.frag", dir );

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
	{
		fprintf( stderr, "CGLChoosePixelFormat failed\n" );
		return 1;
	}
	CGLContextObj ctx;
	if( CGLCreateContext( pix, NULL, &ctx ) != kCGLNoError )
	{
		fprintf( stderr, "CGLCreateContext failed\n" );
		return 1;
	}
	CGLSetCurrentContext( ctx );

	printf( "GL %s / GLSL %s\n", glGetString( GL_VERSION ), glGetString( GL_SHADING_LANGUAGE_VERSION ) );
	GLint maxFragUniforms = 0;
	glGetIntegerv( GL_MAX_FRAGMENT_UNIFORM_COMPONENTS, &maxFragUniforms );
	printf( "GL_MAX_FRAGMENT_UNIFORM_COMPONENTS = %d\n", maxFragUniforms );

	char*  vsrc = slurp( vp );
	char*  fsrc = slurp( fp );
	GLuint vs   = compile( GL_VERTEX_SHADER, vsrc, "colorgrade.vert" );
	GLuint fs   = compile( GL_FRAGMENT_SHADER, fsrc, "colorgrade.frag" );

	GLuint prog = glCreateProgram();
	glAttachShader( prog, vs );
	glAttachShader( prog, fs );
	// Matches ffglex::FFGLScreenQuad's attribute layout.
	glBindAttribLocation( prog, 0, "vPosition" );
	glBindAttribLocation( prog, 1, "vUV" );
	glLinkProgram( prog );

	GLint linked = 0;
	glGetProgramiv( prog, GL_LINK_STATUS, &linked );
	char    log[ 8192 ];
	GLsizei len = 0;
	glGetProgramInfoLog( prog, sizeof( log ), &len, log );
	if( len > 0 )
		printf( "-- link log --\n%s\n", log );
	if( !linked )
	{
		printf( "FAIL: program did not link\n" );
		return 1;
	}
	printf( "PASS  program links\n" );

	// Every uniform the plugin sets must actually exist after linking. A
	// uniform the compiler optimised away reports -1, which is harmless, but a
	// MISSPELLED one reports -1 too and silently does nothing forever.
	const char* uniforms[] = { "InputTexture", "MaxUV", "Gain", "Exposure", "Contrast",
	                           "Highlights", "Shadows", "Whites", "Blacks", "Gamma",
	                           "Vibrance", "Saturation", "Mix", "DitherOn", "BypassOn" };
	int missing = 0;
	for( size_t i = 0; i < sizeof( uniforms ) / sizeof( uniforms[ 0 ] ); ++i )
	{
		GLint loc = glGetUniformLocation( prog, uniforms[ i ] );
		if( loc < 0 )
		{
			printf( "FAIL  uniform '%s' not found\n", uniforms[ i ] );
			++missing;
		}
	}
	if( missing )
		return 1;
	printf( "PASS  all %zu uniforms present\n", sizeof( uniforms ) / sizeof( uniforms[ 0 ] ) );

	free( vsrc );
	free( fsrc );
	CGLSetCurrentContext( NULL );
	CGLDestroyContext( ctx );
	CGLDestroyPixelFormat( pix );
	return 0;
}
