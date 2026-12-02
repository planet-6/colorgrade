// The parameter table, checked without a GL context and without Resolume.
//
// This test exists because the offscreen shader suite -- 19 GPU-vs-reference
// cases, 12 property tests, all green -- could not see the worst bug this
// plugin has had. The shader was right; the PARAMETER REGISTRATION was wrong,
// and dropping the effect on a clip with every slider untouched blew the frame
// to white. Nothing that renders a pixel can catch that, because the harness
// sets the uniforms itself and never asks the plugin what its defaults are.
//
//   c++ -std=c++17 -O2 -o /tmp/cg_test_params tools/test_params.cpp \
//       src/ColorGradePlugin.cpp build/vendor-ffgl/libffgl-sdk.a \
//       -I<ffgl includes> -framework OpenGL -framework CoreFoundation
#include "../src/ColorGradePlugin.h"

#include <cmath>
#include <cstring>
#include <cstdio>
#include <string>

// GetParamDefault bit-puns the float into FFMixed::UIntValue rather than
// carrying a float member. Reading it back any other way is undefined.
static float DefaultOf( const FFMixed& mixed )
{
	float f;
	std::memcpy( &f, &mixed.UIntValue, sizeof( f ) );
	return f;
}

static int failures = 0;

static void Check( bool ok, const std::string& what, const std::string& detail = "" )
{
	std::printf( "%s  %s%s%s\n", ok ? "PASS" : "FAIL", what.c_str(),
	             detail.empty() ? "" : "   ", detail.c_str() );
	if( !ok )
		++failures;
}

int main()
{
	ColorGradePlugin plugin;

	const unsigned int n = plugin.GetNumParams();
	Check( n == 15, "the plugin registers 15 parameters", "got " + std::to_string( n ) );

	for( unsigned int i = 0; i < n; ++i )
	{
		const std::string name  = plugin.GetParamName( i );
		const float       def   = DefaultOf( plugin.GetParamDefault( i ) );
		const RangeStruct range = plugin.GetParamRange( i );
		const bool        isBool = ( name == "Dither" || name == "Bypass" );

		// 1. The default the host is told about must equal the value the plugin
		//    actually holds. These are two different code paths -- the ctor's
		//    SetParamInfo and the member initialiser -- and the whole point of
		//    "adding the effect changes nothing" is that they agree.
		const float held = plugin.GetFloatParameter( i );
		Check( std::fabs( def - held ) < 1e-6f,
		       name + ": declared default matches the value the plugin holds",
		       "declared " + std::to_string( def ) + ", holds " + std::to_string( held ) );

		if( isBool )
			continue;

		// 2. The default must lie INSIDE the declared range. This is the check
		//    that would have caught the blow-up: R Gain declared a default of
		//    0.5 against a range of 50..150, so the host clamped it to 50 and
		//    sent 50 back as a real value.
		Check( def >= range.min - 1e-4f && def <= range.max + 1e-4f,
		       name + ": default lies inside the declared range",
		       "default " + std::to_string( def ) + " vs [" + std::to_string( range.min ) + ", " + std::to_string( range.max ) + "]" );

		// 3. Feeding the declared default back in must be a no-op -- this is
		//    literally what the host does on instantiation, and what it does
		//    again every time a composition is loaded.
		plugin.SetFloatParameter( i, def );
		Check( std::fabs( plugin.GetFloatParameter( i ) - def ) < 1e-4f,
		       name + ": the host's instantiation round trip is a no-op",
		       "sent " + std::to_string( def ) + ", read back " + std::to_string( plugin.GetFloatParameter( i ) ) );

		// 4. Both ends of the range must survive the same round trip. A
		//    Normalize/Denormalize pair hiding anywhere fails here even when
		//    the centre happens to look right.
		for( float end : { range.min, range.max } )
		{
			plugin.SetFloatParameter( i, end );
			const float back = plugin.GetFloatParameter( i );
			Check( std::fabs( back - end ) < 1e-3f,
			       name + ": " + std::to_string( end ) + " survives the round trip",
			       "read back " + std::to_string( back ) );
		}
		plugin.SetFloatParameter( i, def );
	}

	// 5. Every parameter's neutral position is the CENTRE of its travel, Mix
	//    aside. Not cosmetic: a Resolume slider is dragged, not typed, so an
	//    off-centre neutral means the useful half of the control is the half
	//    you cannot reach comfortably. Documented in CLAUDE.md as a rule to
	//    keep, so it is asserted rather than left to good intentions.
	for( unsigned int i = 0; i < n; ++i )
	{
		const std::string name = plugin.GetParamName( i );
		if( name == "Dither" || name == "Bypass" || name == "Mix" )
			continue;
		const RangeStruct range = plugin.GetParamRange( i );
		const float       def   = DefaultOf( plugin.GetParamDefault( i ) );
		const float       mid   = 0.5f * ( range.min + range.max );
		Check( std::fabs( def - mid ) < 1e-3f * std::fmax( 1.0f, range.max - range.min ),
		       name + ": neutral sits at the centre of the slider's travel",
		       "default " + std::to_string( def ) + ", centre " + std::to_string( mid ) );
	}

	// 6. An unknown index must not fail. The SDK deletes the whole instance the
	//    moment a setter returns FF_FAIL, before InitGL, silently.
	Check( plugin.SetFloatParameter( 999, 0.5f ) == FF_SUCCESS,
	       "an unknown parameter index is ignored, not failed" );
	Check( plugin.SetTextParameter( 999, "x" ) == FF_SUCCESS,
	       "an unknown text parameter index is ignored, not failed" );

	std::printf( failures == 0 ? "\nall parameter table tests passed\n" : "\n%d FAILURE(S)\n", failures );
	return failures == 0 ? 0 : 1;
}
