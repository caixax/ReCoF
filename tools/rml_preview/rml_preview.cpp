// ReCoF (B600): draws an RML page of the RmlUi trial into a PNG without the game, with the game's renderer
// (src/cl_dll/rc_rml_render.cpp) on a hidden window's OpenGL context and a framebuffer object, so a page can be checked
// and shown from the build machine. tools/rml_preview.py builds and runs it:
//   rml_preview <folders> <page> <out.tga> <width> <height> [hover x y] [click x y]...
// The page's files come from the first of the folders (separated by ;) that has them, the cvars model has fixed values
#include <RmlUi/Core.h>
#include "../../src/cl_dll/rc_rml_render.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <gl/gl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void ( APIENTRY *GenFramebuffers_t )( GLsizei, GLuint * );
typedef void ( APIENTRY *BindFramebuffer_t )( GLenum, GLuint );
typedef void ( APIENTRY *FramebufferTexture2D_t )( GLenum, GLenum, GLenum, GLuint, GLint );
#define RC_GL_FRAMEBUFFER			0x8D40
#define RC_GL_COLOR_ATTACHMENT0		0x8CE0

static char g_szRoots[4][MAX_PATH];
static int g_nRoots;

class CPreviewSystem : public Rml::SystemInterface
{
public:
	double GetElapsedTime() override { return m_flTime; }
	bool LogMessage( Rml::Log::Type type, const Rml::String &message ) override
	{
		fprintf( stderr, "%s: %s\n", type <= Rml::Log::LT_WARNING ? "warning" : "info", message.c_str() );
		return true;
	}
	double m_flTime = 0;
};

class CPreviewFiles : public Rml::FileInterface
{
public:
	Rml::FileHandle Open( const Rml::String &path ) override
	{
		for ( int i = 0; i < g_nRoots; i++ )
		{
			char full[MAX_PATH * 2];
			_snprintf( full, sizeof( full ), "%s/%s", g_szRoots[i], path.c_str() );
			FILE *f = fopen( full, "rb" );
			if ( f )
				return (Rml::FileHandle)f;
		}
		return 0;
	}
	void Close( Rml::FileHandle file ) override { fclose( (FILE *)file ); }
	size_t Read( void *buffer, size_t size, Rml::FileHandle file ) override { return fread( buffer, 1, size, (FILE *)file ); }
	bool Seek( Rml::FileHandle file, long offset, int origin ) override { return fseek( (FILE *)file, offset, origin ) == 0; }
	size_t Tell( Rml::FileHandle file ) override { return ftell( (FILE *)file ); }
};

static void Fail( const char *what )
{
	fprintf( stderr, "rml_preview: %s\n", what );
	exit( 1 );
}

int main( int argc, char **argv )
{
	if ( argc < 6 )
		Fail( "usage: rml_preview <folders> <page> <out.tga> <width> <height> [hover x y] [click x y]..." );
	for ( char *p = strtok( argv[1], ";" ); p && g_nRoots < 4; p = strtok( NULL, ";" ) )
		strncpy( g_szRoots[g_nRoots++], p, MAX_PATH - 1 );
	const int w = atoi( argv[4] ), h = atoi( argv[5] );

	// a hidden window for a legacy context like the engine's (RGBA, depth, no stencil)
	WNDCLASSA wc = {};
	wc.style = CS_OWNDC;
	wc.lpfnWndProc = DefWindowProcA;
	wc.hInstance = GetModuleHandleA( NULL );
	wc.lpszClassName = "rml_preview";
	RegisterClassA( &wc );
	HWND hwnd = CreateWindowA( "rml_preview", "rml_preview", WS_POPUP, 0, 0, 16, 16, NULL, NULL, wc.hInstance, NULL );
	HDC dc = GetDC( hwnd );
	PIXELFORMATDESCRIPTOR pfd = { sizeof( pfd ), 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32 };
	pfd.cDepthBits = 24;
	SetPixelFormat( dc, ChoosePixelFormat( dc, &pfd ), &pfd );
	HGLRC rc = wglCreateContext( dc );
	if ( !rc || !wglMakeCurrent( dc, rc ) )
		Fail( "no OpenGL context" );

	GenFramebuffers_t GenFramebuffers = (GenFramebuffers_t)wglGetProcAddress( "glGenFramebuffersEXT" );
	BindFramebuffer_t BindFramebuffer = (BindFramebuffer_t)wglGetProcAddress( "glBindFramebufferEXT" );
	FramebufferTexture2D_t FramebufferTexture2D = (FramebufferTexture2D_t)wglGetProcAddress( "glFramebufferTexture2DEXT" );
	if ( !GenFramebuffers || !BindFramebuffer || !FramebufferTexture2D )
		Fail( "no framebuffer objects" );
	GLuint tex, fbo;
	glGenTextures( 1, &tex );
	glBindTexture( GL_TEXTURE_2D, tex );
	glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST );
	glBindTexture( GL_TEXTURE_2D, 0 );
	GenFramebuffers( 1, &fbo );
	BindFramebuffer( RC_GL_FRAMEBUFFER, fbo );
	FramebufferTexture2D( RC_GL_FRAMEBUFFER, RC_GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0 );

	CPreviewSystem system;
	CPreviewFiles files;
	CRcRmlRender render;
	Rml::SetSystemInterface( &system );
	Rml::SetFileInterface( &files );
	Rml::SetRenderInterface( &render );
	Rml::Initialise();
	Rml::LoadFontFace( "resource/rml/fonts/Inter-Regular-recof.ttf", true );
	Rml::LoadFontFace( "resource/rml/fonts/Inter-SemiBold-recof.ttf", "Inter", Rml::Style::FontStyle::Normal, (Rml::Style::FontWeight)600 );
	Rml::Context *context = Rml::CreateContext( "preview", Rml::Vector2i( w, h ) );
	context->SetDensityIndependentPixelRatio( h / 1080.0f );

	// the trial page's cvars, at the game's defaults
	static float s_Values[] = { 3, 0.8f, 0.6f, 1, 0, 1, 0.7f, 1, 1, 0, 0, 1 };
	static const char *s_Names[] = { "sensitivity", "volume", "music", "brightness", "hud_scale", "menu_scale", "gamma",
		"fov", "crosshair", "smooth_frames", "speedometer", "subtitles" };
	if ( Rml::DataModelConstructor model = context->CreateDataModel( "cvars" ) )
	{
		for ( int i = 0; i < (int)( sizeof( s_Names ) / sizeof( s_Names[0] ) ); i++ )
		{
			float *p = &s_Values[i];
			const bool flag = i >= 8;
			model.BindFunc( s_Names[i],
				[p, flag]( Rml::Variant &v ) { if ( flag ) v = *p != 0; else v = *p; },
				[p, flag]( const Rml::Variant &v ) { *p = flag ? ( v.Get<bool>() ? 1.0f : 0.0f ) : v.Get<float>(); } );
		}
	}

	// a campaign menu's model (B605), with sample values: two of its five slots used
	struct Slot { int number = 0; bool used = false; Rml::String text; };
	static Rml::Vector<Slot> s_Slots;
	for ( int i = 1; i <= 5; i++ )
	{
		Slot slot;
		slot.number = i;
		slot.used = i <= 2;
		slot.text = i == 1 ? "Template: first room - Sun Dec 20 21:14:02 2026" : i == 2 ? "Template: last room - Sun Dec 20 21:30:47 2026" : "";
		s_Slots.push_back( slot );
	}
	if ( Rml::DataModelConstructor model = context->CreateDataModel( "campaign" ) )
	{
		if ( auto slot = model.RegisterStruct<Slot>() )
		{
			slot.RegisterMember( "number", &Slot::number );
			slot.RegisterMember( "used", &Slot::used );
			slot.RegisterMember( "text", &Slot::text );
		}
		model.RegisterArray<Rml::Vector<Slot>>();
		model.Bind( "slots", &s_Slots );
		model.BindFunc( "title", []( Rml::Variant &v ) { v = Rml::String( "ReCoF Template" ); } );
		model.BindFunc( "author", []( Rml::Variant &v ) { v = Rml::String( "ReCoF" ); } );
		model.BindFunc( "folder", []( Rml::Variant &v ) { v = Rml::String( "rctemplate" ); } );
		model.BindFunc( "first_map", []( Rml::Variant &v ) { v = Rml::String( "rctemplate1" ); } );
		model.BindFunc( "has_saves", []( Rml::Variant &v ) { v = true; } );
	}

	// B633: the VR menu's model; RC_VR_PAGE (main, settings, controls) and RC_VR_INGAME in the environment pick what shows
	if ( Rml::DataModelConstructor model = context->CreateDataModel( "vr" ) )
	{
		static const struct { const char *name; float value; } rgVr[] = { { "snapturn", 45 }, { "turnspeed", 180 }, { "vignette", 0 },
			{ "movehand", 0 }, { "roomscale", 1 }, { "physcrouch", 1 }, { "twohand", 1 }, { "holsters", 1 }, { "swing", 2.2f }, { "handshots", 1 }, { "mainhand", 1 }, { "holdgrip", 0 }, { "reload", 1 }, { "pump", 1 }, { "hints", 63 }, { "aimpitch", 35 }, { "hand_fwd", 0 }, { "hand_up", 0 },
			{ "handscale", 1 }, { "lefthand", 1 }, { "hud_dist", 1.6f }, { "hud_width", 1.5f }, { "menu_dist", 1.8f }, { "menu_width", 2.2f },
			{ "mirror", 1 }, { "renderscale", 1 }, { "msaa", 4 } };
		for ( const auto &c : rgVr )
		{
			const float value = c.value;
			model.BindFunc( c.name, [value]( Rml::Variant &v ) { v = value; } );
		}
		model.BindFunc( "ingame", []( Rml::Variant &v ) { v = getenv( "RC_VR_INGAME" ) != NULL; } );
		model.BindFunc( "page", []( Rml::Variant &v ) { v = Rml::String( getenv( "RC_VR_PAGE" ) ? getenv( "RC_VR_PAGE" ) : "main" ); } );
		model.BindFunc( "version", []( Rml::Variant &v ) { v = Rml::String( "0.0.0" ); } );
		// B637: the Controls page (rc_vr.cpp has the lists); RC_VR_HOT is the control the laser is on
		struct Act { Rml::String id, title; };
		static Rml::Vector<Act> s_Acts;
		static const char *rgAct[][2] = { { "attack", "Fire" }, { "attack2", "Aim, second attack" }, { "attack3", "Third attack" }, { "use", "Use, pick up" },
			{ "reload", "Reload" }, { "jump", "Jump" }, { "duck", "Crouch" }, { "sprint", "Sprint" }, { "dodge", "Dodge" }, { "inventory", "Inventory" },
			{ "objectives", "Current objective" }, { "toggle", "Weapon's other function" }, { "nextslot", "Next quick slot" }, { "slot1", "Quick slot 1" },
			{ "slot2", "Quick slot 2" }, { "slot3", "Quick slot 3" }, { "flashlight", "Flashlight in co-op" }, { "menu", "This menu" }, { "none", "Nothing" } };
		static const char *rgBind[][2] = { { "lt", "Aim, second attack" }, { "lg", "Dodge" }, { "x", "Inventory" }, { "y", "This menu" }, { "ls", "Sprint" },
			{ "rt", "Fire" }, { "rg", "Use, pick up" }, { "a", "Reload" }, { "b", "Next quick slot" }, { "rs", "Weapon's other function" }, { "ru", "Jump" }, { "rd", "Crouch" } };
		if ( auto e = model.RegisterStruct<Act>() )
		{
			e.RegisterMember( "id", &Act::id );
			e.RegisterMember( "title", &Act::title );
		}
		model.RegisterArray<Rml::Vector<Act>>();
		for ( const auto &a : rgAct )
			s_Acts.push_back( { a[0], a[1] } );
		model.Bind( "actions", &s_Acts );
		for ( const auto &b : rgBind )
		{
			const Rml::String title = b[1];
			model.BindFunc( Rml::String( "bind_" ) + b[0], [title]( Rml::Variant &v ) { v = title; } );
		}
		static const Rml::String s_Hot = getenv( "RC_VR_HOT" ) ? getenv( "RC_VR_HOT" ) : "";
		model.BindFunc( "hot", []( Rml::Variant &v ) { v = s_Hot; } );
		model.BindFunc( "binding", []( Rml::Variant &v ) { v = s_Hot; } );
		model.BindFunc( "bound", []( Rml::Variant &v ) { v = Rml::String( "reload" ); } );
		for ( const char *ev : { "act", "show", "set", "step", "hover", "pick", "bindto", "defaults" } )
			model.BindEventCallback( ev, []( Rml::DataModelHandle, Rml::Event &, const Rml::VariantList & ) {} );
	}

	// B615: the Custom Campaign browser's model, a few campaigns as the game would list them
	struct Camp { int index = 0; Rml::String title, author, version, about, icon, thumb; bool saves = false, menu = false; };
	static Rml::Vector<Camp> s_Camps;
	static Camp s_Cur;
	static int s_Sel = 0;
	{
		Camp c;
		c.index = 0; c.title = "ReCoF Template"; c.author = "ReCoF"; c.version = "1.1"; c.saves = true; c.menu = true;
		c.icon = "/custom/rctemplate/resource/icon.tga"; c.thumb = "/custom/rctemplate/resource/thumbnail.png";
		c.about = "Two small rooms that show the pieces most campaigns use: a save point, a note, a key and its door, a monster, "
			"a level change, a chapter title, a scripted keypad and an ending. The map sources are in sdk/template of the ReCoF repository.";
		s_Camps.push_back( c );
		const char *titles[] = { "Memories", "Halloween Collaboration", "A campaign with a rather long title that does not fit", "Hotel Terror" };
		const char *authors[] = { "Team Psykskallar & Community", "Cry of Fear Community", "Somebody", "Bob" };
		for ( int i = 0; i < 4; i++ )
		{
			Camp d;
			d.index = i + 1; d.title = titles[i]; d.author = authors[i];
			s_Camps.push_back( d );
		}
		s_Cur = s_Camps[0];
	}
	if ( Rml::DataModelConstructor model = context->CreateDataModel( "campaigns" ) )
	{
		if ( auto e = model.RegisterStruct<Camp>() )
		{
			e.RegisterMember( "index", &Camp::index );
			e.RegisterMember( "title", &Camp::title );
			e.RegisterMember( "author", &Camp::author );
			e.RegisterMember( "version", &Camp::version );
			e.RegisterMember( "about", &Camp::about );
			e.RegisterMember( "icon", &Camp::icon );
			e.RegisterMember( "thumb", &Camp::thumb );
			e.RegisterMember( "saves", &Camp::saves );
			e.RegisterMember( "menu", &Camp::menu );
		}
		model.RegisterArray<Rml::Vector<Camp>>();
		model.Bind( "list", &s_Camps );
		model.Bind( "cur", &s_Cur );
		model.Bind( "sel", &s_Sel );
		for ( const char *ev : { "select", "play", "load", "back" } )
			model.BindEventCallback( ev, []( Rml::DataModelHandle, Rml::Event &, const Rml::VariantList & ) {} );
	}

	Rml::ElementDocument *doc = context->LoadDocument( argv[2] );
	if ( !doc )
		Fail( "could not load the page" );
	doc->Show();

	// the input on the command line, then a few frames for the transitions
	for ( int i = 6; i + 2 < argc; i += 3 )
	{
		const int x = atoi( argv[i + 1] ), y = atoi( argv[i + 2] );
		context->Update();
		context->ProcessMouseMove( x, y, 0 );
		if ( !strcmp( argv[i], "click" ) )
		{
			context->ProcessMouseButtonDown( 0, 0 );
			context->ProcessMouseButtonUp( 0, 0 );
		}
	}
	for ( int i = 0; i < 20; i++ )
	{
		system.m_flTime += 0.05;
		context->Update();
	}

	glClearColor( 0.08f, 0.08f, 0.09f, 1 );
	glClear( GL_COLOR_BUFFER_BIT );
	render.Begin( w, h );
	context->Render();
	render.End();
	glFinish();

	// a 32-bit TGA, bottom row first as OpenGL reads it
	unsigned char *pixels = (unsigned char *)malloc( (size_t)w * h * 4 );
	glReadPixels( 0, 0, w, h, 0x80E1 /* GL_BGRA */, GL_UNSIGNED_BYTE, pixels );
	FILE *f = fopen( argv[3], "wb" );
	if ( !f )
		Fail( "could not write the picture" );
	unsigned char head[18] = { 0, 0, 2 };
	head[12] = w & 255; head[13] = w >> 8; head[14] = h & 255; head[15] = h >> 8; head[16] = 32; head[17] = 8;
	fwrite( head, 1, 18, f );
	fwrite( pixels, 1, (size_t)w * h * 4, f );
	fclose( f );

	GLenum err = glGetError();
	if ( err )
		fprintf( stderr, "warning: GL error 0x%x\n", err );
	Rml::Shutdown();
	wglMakeCurrent( NULL, NULL );
	wglDeleteContext( rc );
	DestroyWindow( hwnd );
	return 0;
}
