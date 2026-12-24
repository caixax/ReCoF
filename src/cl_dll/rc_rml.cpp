//-----------------------------------------------------------------------------
// ReCoF (B600): an RmlUi trial. RmlUi (MIT, src/external/RmlUi) lays out pages written in RML and RCSS (HTML and
// CSS for game interfaces) and draws them with rc_rml_render.cpp on the game's OpenGL context, inside a VGUI1 panel
// that covers the screen, so it sits over the game and the picture menu like the other VGUI1 screens and gets the
// mouse from VGUI1 and the keyboard from HUD_Key_Event. Text goes through FreeType (src/external/freetype) with the
// Inter faces the menus use. Nothing runs until a page is opened:
//   rml_open <page>	opens an RML page from the game's files (resource/rml/...), in place of the open one
//   rml_demo			opens resource/rml/demo.rml
//   rml_close			closes it
//   rml_reload			reads the open page and its style sheets again (to edit a page with the game running)
//   rml_debug			RmlUi's debugger over the page (the element tree, styles, the log)
// A page runs game commands from its event attributes, onclick="rml_close" or onchange="exec x.cfg", and the data
// model "cvars" shows and sets console variables: <input type="range" data-value="sensitivity"/>
//-----------------------------------------------------------------------------

// RmlUi first: the game's headers define macros (min, max and Windows' A and W names) its headers would trip on
#include <RmlUi/Core.h>
#include <RmlUi/Debugger.h>
#include "rc_rml_render.h"

#include "hud.h"
#include "cl_util.h"
#include "vgui_TeamFortressViewport.h"
#include "keydefs.h"
#include "GameMenu_guess.h"
#include "Difficulty_guess.h"
#include "SaveLoad_guess.h"
#include "rc_campaign.h"
#include "rc_version.h"
#include "rc_vr.h"
#include "parsemsg.h"
#include <shellapi.h>

#include <string.h>

void IrrKlangPlayMP3_guess( const char *pszFile );	// mp3.cpp
void IrrKlangSetLoop_guess( bool bLoop );
void IrrKlangStop_guess( float flFadeTime );
void IrrKlangPlaySFX_guess( const char *pszFile, int iType, bool bFlag, vec3_t vecOrigin );

#define RC_RML_DEMO		"resource/rml/demo.rml"
#define RC_RML_FONTS	"resource/rml/fonts/"

//-----------------------------------------------------------------------------
// the engine's side of RmlUi: time, the console log, the clipboard and the game's file system
//-----------------------------------------------------------------------------
class CRcRmlSystem : public Rml::SystemInterface
{
public:
	double GetElapsedTime() override
	{
		LARGE_INTEGER now, freq;
		QueryPerformanceCounter( &now );
		QueryPerformanceFrequency( &freq );
		if ( !m_llStart )
			m_llStart = now.QuadPart;
		return (double)( now.QuadPart - m_llStart ) / (double)freq.QuadPart;
	}

	bool LogMessage( Rml::Log::Type type, const Rml::String &message ) override
	{
		char line[900];
		_snprintf( line, sizeof( line ) - 2, "RmlUi: %s", message.c_str() );
		line[sizeof( line ) - 2] = 0;
		strcat( line, "\n" );
		if ( type <= Rml::Log::LT_WARNING )
			gEngfuncs.Con_Printf( "%s", line );
		else
			gEngfuncs.Con_DPrintf( "%s", line );
		return true;
	}

	void SetClipboardText( const Rml::String &text ) override
	{
		if ( !OpenClipboard( NULL ) )
			return;
		EmptyClipboard();
		HGLOBAL h = GlobalAlloc( GMEM_MOVEABLE, text.size() + 1 );
		if ( h )
		{
			memcpy( GlobalLock( h ), text.c_str(), text.size() + 1 );
			GlobalUnlock( h );
			SetClipboardData( CF_TEXT, h );
		}
		CloseClipboard();
	}

	void GetClipboardText( Rml::String &text ) override
	{
		text.clear();
		if ( !OpenClipboard( NULL ) )
			return;
		HANDLE h = GetClipboardData( CF_TEXT );
		if ( h )
		{
			const char *p = (const char *)GlobalLock( h );
			if ( p )
				text = p;
			GlobalUnlock( h );
		}
		CloseClipboard();
	}

private:
	LONGLONG m_llStart = 0;
};

struct RcRmlFile
{
	byte *data;
	size_t size, pos;
};

static char s_szRcRmlFolder[RC_CAMPAIGN_FOLDER];	// B605: the campaign whose menu shows: its folder is read first

class CRcRmlFiles : public Rml::FileInterface
{
public:
	Rml::FileHandle Open( const Rml::String &path ) override
	{
		// B605: a campaign menu's pictures, fonts and style sheets from the campaign's folder first, then the game's
		if ( s_szRcRmlFolder[0] && path.compare( 0, 7, "custom/" ) )
		{
			if ( Rml::FileHandle f = Load( Rml::String( "custom/" ) + s_szRcRmlFolder + "/" + path ) )
				return f;
		}
		return Load( path );
	}

	static Rml::FileHandle Load( const Rml::String &path )
	{
		int size = 0;
		byte *data = gEngfuncs.COM_LoadFile( (char *)path.c_str(), 5, &size );
		if ( !data )
			return 0;
		return (Rml::FileHandle) new RcRmlFile{ data, (size_t)size, 0 };
	}

	void Close( Rml::FileHandle file ) override
	{
		RcRmlFile *f = (RcRmlFile *)file;
		gEngfuncs.COM_FreeFile( f->data );
		delete f;
	}

	size_t Read( void *buffer, size_t size, Rml::FileHandle file ) override
	{
		RcRmlFile *f = (RcRmlFile *)file;
		if ( size > f->size - f->pos )
			size = f->size - f->pos;
		memcpy( buffer, f->data + f->pos, size );
		f->pos += size;
		return size;
	}

	bool Seek( Rml::FileHandle file, long offset, int origin ) override
	{
		RcRmlFile *f = (RcRmlFile *)file;
		long base = origin == SEEK_CUR ? (long)f->pos : origin == SEEK_END ? (long)f->size : 0;
		if ( base + offset < 0 || base + offset > (long)f->size )
			return false;
		f->pos = base + offset;
		return true;
	}

	size_t Tell( Rml::FileHandle file ) override { return ( (RcRmlFile *)file )->pos; }
	size_t Length( Rml::FileHandle file ) override { return ( (RcRmlFile *)file )->size; }
};

//-----------------------------------------------------------------------------
// event attributes: in ReCoF's own pages (rml_open) the value is a game command line; in a campaign's menu it is one of
// the actions RcRml_CampaignAction knows, never a command (B605)
//-----------------------------------------------------------------------------
static bool RcRml_IsCampaignDoc( Rml::ElementDocument *doc );
static void RcRml_CampaignAction( const Rml::String &line );
static bool RcRml_IsScriptDoc( Rml::ElementDocument *doc );
static void RcRml_PageAction( const Rml::String &line, Rml::Event &event );

class CRcRmlCommand : public Rml::EventListener
{
public:
	CRcRmlCommand( const Rml::String &cmd ) : m_Cmd( cmd ) {}
	void ProcessEvent( Rml::Event &event ) override
	{
		if ( m_Cmd.empty() )
			return;
		Rml::Element *el = event.GetCurrentElement();
		if ( RcRml_IsScriptDoc( el ? el->GetOwnerDocument() : NULL ) )
		{
			RcRml_PageAction( m_Cmd, event );	// B606
			return;
		}
		if ( RcRml_IsCampaignDoc( el ? el->GetOwnerDocument() : NULL ) )
		{
			RcRml_CampaignAction( m_Cmd );
			return;
		}
		gEngfuncs.pfnClientCmd( (char *)m_Cmd.c_str() );	// run next frame, out of RmlUi's event dispatch
	}
	void OnDetach( Rml::Element * ) override { delete this; }

private:
	Rml::String m_Cmd;
};

class CRcRmlEvents : public Rml::EventListenerInstancer
{
public:
	Rml::EventListener *InstanceEventListener( const Rml::String &value, Rml::Element * ) override
	{
		return new CRcRmlCommand( value );
	}
};

//-----------------------------------------------------------------------------
// the data model "cvars": each name below shows its console variable and sets it when a control changes it
//-----------------------------------------------------------------------------
struct RcRmlCvar_t
{
	const char *pszName;	// the name in the page
	const char *pszCvar;
	bool bFlag;				// 0 or 1, for a checkbox (data-checked)
};

static const RcRmlCvar_t s_RcRmlCvars[] =
{
	{ "sensitivity",	"sensitivity",		false },
	{ "volume",			"volume",			false },
	{ "music",			"MP3Volume",		false },
	{ "fov",			"default_fov",		false },
	{ "hud_scale",		"rc_hud_scale",		false },
	{ "menu_scale",		"rc_menu_scale",	false },
	{ "brightness",		"brightness",		false },
	{ "gamma",			"gamma",			false },
	{ "crosshair",		"crosshair",		true },
	{ "smooth_frames",	"rc_smoothframes",	true },
	{ "speedometer",	"rc_speedometer",	true },
	{ "subtitles",		"cl_subtitles",		true },
};

static float RcRmlCvarValue( const char *pszCvar )
{
	cvar_t *c = gEngfuncs.pfnGetCvarPointer( pszCvar );
	return c ? c->value : 0;
}

// the settings above in a data model ("cvars", and the campaign menus' "campaign" too)
static void RcRml_BindCvars( Rml::DataModelConstructor &model )
{
	for ( const RcRmlCvar_t &c : s_RcRmlCvars )
	{
		const char *pszCvar = c.pszCvar;
		if ( c.bFlag )
			model.BindFunc( c.pszName,
				[pszCvar]( Rml::Variant &v ) { v = RcRmlCvarValue( pszCvar ) != 0; },
				[pszCvar]( const Rml::Variant &v ) { gEngfuncs.Cvar_SetValue( (char *)pszCvar, v.Get<bool>() ? 1.0f : 0.0f ); } );
		else
			model.BindFunc( c.pszName,
				[pszCvar]( Rml::Variant &v ) { v = RcRmlCvarValue( pszCvar ); },
				[pszCvar]( const Rml::Variant &v ) { gEngfuncs.Cvar_SetValue( (char *)pszCvar, v.Get<float>() ); } );
	}
}

//-----------------------------------------------------------------------------
// B605: the campaign whose own menu shows, and its five save slots, for the data model "campaign"
//-----------------------------------------------------------------------------
struct RcRmlCampaign_t
{
	char szFolder[RC_CAMPAIGN_FOLDER];
	char szKey[RC_CAMPAIGN_KEY];
	char szFirstMap[64];
	char szTitle[64];
	char szAuthor[64];
};

struct RcRmlSlot
{
	int number = 0;
	bool used = false;
	Rml::String text;	// the save info line: the place and the date
};

static RcRmlCampaign_t		s_RcRmlCamp;
static Rml::Vector<RcRmlSlot>	s_RcRmlSlots;

// B615: the Custom Campaign browser's entries, for the data model "campaigns"
struct RcRmlCampEntry
{
	int index = -1;				// in CGameMenu::m_Campaigns_guess
	Rml::String title, author, version, about, icon, thumb;
	Rml::String needs;			// B628: the ReCoF its "recof" key asks for, when that is newer than this one
	Rml::String website;		// B628: its "website", an http or https address
	bool saves = false;			// it has saves of its own
	bool menu = false;			// it has a menu of its own (resource/rml/menu.rml)
};
static Rml::Vector<RcRmlCampEntry>	s_RcRmlCamps;
static RcRmlCampEntry				s_RcRmlCampCur;	// the selected one
static int							s_iRcRmlCampSel = -1;
static bool							s_bRcRmlBrowser;	// ReCoF's page that shows is the browser
static void RcRml_BrowserEvent( const char *pszVerb, int n );
static char							s_szRcRmlBrowserDo[8];	// play, load or back, run by RcRml_Frame

//-----------------------------------------------------------------------------
// B633: the menu in a headset (rc_vr.cpp, rc_vrmenu.cpp): ReCoF's page resource/rml/vrmenu.rml with large buttons for
// the laser, the headset's settings and what the controllers do. It takes the picture menu's place on a menu map, and Y
// opens it in a level, over the paused game. The data model "vr" has:
//   ingame, page, version		where it is, the part that shows (main, settings, controls), ReCoF's version
//   the rc_vr_ settings		by their name without rc_vr_ (s_pszRcRmlVrCvars)
//   bind_<control>, hot, binding, bound		B637: the title of what a control does (rc_vr_bind_*), the control the laser is
//								on, the one that gets another action (page "bind") and what it does now;  actions: id and title of each
//   hover( control ), pick( control ), bindto( action ), defaults()	the Controls page
//   act( name )				a button (RcRml_VrDo);  show( page );  set( name, value );  step( name, by, min, max )
//-----------------------------------------------------------------------------
static bool			s_bRcRmlVr;			// ReCoF's page that shows is the VR menu
static bool			s_bRcRmlVrGame;		// opened in a level, which it paused
static Rml::String	s_RcRmlVrPage = "main";
static char			s_szRcRmlVrDo[24];	// a button's action, run by RcRml_Frame, out of RmlUi's event handling
static Rml::DataModelHandle	s_RcRmlVrModel;

static const char *s_pszRcRmlVrCvars[] = { "snapturn", "turnspeed", "vignette", "movehand", "roomscale", "physcrouch", "twohand", "holsters",
	"swing", "handshots", "mainhand", "holdgrip", "reload", "pump", "hints", "aimpitch", "hand_fwd", "hand_up", "handscale", "lefthand", "hud_dist", "hud_width", "menu_dist", "menu_width", "mirror",
	"renderscale", "msaa" };

static void RcRml_VrSet( const Rml::String &name, float value )
{
	for ( const char *psz : s_pszRcRmlVrCvars )
	{
		if ( name != psz )
			continue;
		gEngfuncs.Cvar_SetValue( (char *)( "rc_vr_" + name ).c_str(), value );
		gEngfuncs.pfnPlaySoundByName( "ui/3d_click.wav", 0.3f );
		return;
	}
}

// B637: the Controls page
struct RcRmlVrAct_t
{
	Rml::String id, title;
};
static Rml::Vector<RcRmlVrAct_t> s_RcRmlVrActs;
static Rml::String s_RcRmlVrHot, s_RcRmlVrBinding;

static void RcRml_VrBindModel( Rml::DataModelConstructor &model )
{
	if ( auto e = model.RegisterStruct<RcRmlVrAct_t>() )
	{
		e.RegisterMember( "id", &RcRmlVrAct_t::id );
		e.RegisterMember( "title", &RcRmlVrAct_t::title );
	}
	model.RegisterArray<Rml::Vector<RcRmlVrAct_t>>();
	s_RcRmlVrActs.clear();
	for ( int b = 0; RcVR_ActionId( b ); b++ )
		s_RcRmlVrActs.push_back( { RcVR_ActionId( b ), RcVR_ActionTitle( b ) } );
	model.Bind( "actions", &s_RcRmlVrActs );
	for ( int c = 0; RcVR_ControlId( c ); c++ )
		model.BindFunc( Rml::String( "bind_" ) + RcVR_ControlId( c ), [c]( Rml::Variant &v ) { v = Rml::String( RcVR_ActionTitle( RcVR_Bind( c ) ) ); } );
	model.Bind( "hot", &s_RcRmlVrHot );
	model.Bind( "binding", &s_RcRmlVrBinding );
	model.BindFunc( "bound", []( Rml::Variant &v )
	{
		v = Rml::String();
		for ( int c = 0; RcVR_ControlId( c ); c++ )
		{
			if ( s_RcRmlVrBinding == RcVR_ControlId( c ) )
				v = Rml::String( RcVR_ActionId( RcVR_Bind( c ) ) );
		}
	} );
	model.BindEventCallback( "hover", []( Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args )
	{
		if ( !args.empty() )
			s_RcRmlVrHot = args[0].Get<Rml::String>();
	} );
	model.BindEventCallback( "pick", []( Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args )
	{
		if ( args.empty() )
			return;
		s_RcRmlVrBinding = s_RcRmlVrHot = args[0].Get<Rml::String>();
		s_RcRmlVrPage = "bind";
		gEngfuncs.pfnPlaySoundByName( "ui/3d_click.wav", 0.5f );
	} );
	model.BindEventCallback( "bindto", []( Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args )
	{
		if ( args.empty() || s_RcRmlVrBinding.empty() )
			return;
		RcVR_SetBind( s_RcRmlVrBinding.c_str(), args[0].Get<Rml::String>().c_str() );
		s_RcRmlVrPage = "controls";
		gEngfuncs.pfnPlaySoundByName( "ui/3d_click.wav", 0.5f );
	} );
	model.BindEventCallback( "defaults", []( Rml::DataModelHandle, Rml::Event &, const Rml::VariantList & )
	{
		RcVR_SetBind( NULL, NULL );
		gEngfuncs.pfnPlaySoundByName( "ui/3d_click.wav", 0.5f );
	} );
}

static void RcRml_VrModel( Rml::Context *ctx )
{
	Rml::DataModelConstructor model = ctx->CreateDataModel( "vr" );
	if ( !model )
		return;
	RcRml_VrBindModel( model );
	model.BindFunc( "ingame", []( Rml::Variant &v ) { v = s_bRcRmlVrGame; } );
	model.BindFunc( "page", []( Rml::Variant &v ) { v = s_RcRmlVrPage; } );
	model.BindFunc( "version", []( Rml::Variant &v ) { v = Rml::String( RECOF_VERSION ); } );
	for ( const char *psz : s_pszRcRmlVrCvars )
	{
		const Rml::String cvar = Rml::String( "rc_vr_" ) + psz;
		model.BindFunc( psz, [cvar]( Rml::Variant &v )
		{
			cvar_t *c = gEngfuncs.pfnGetCvarPointer( cvar.c_str() );
			v = c ? c->value : 0.0f;
		} );
	}
	model.BindEventCallback( "act", []( Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args )
	{
		if ( !args.empty() )
			_snprintf( s_szRcRmlVrDo, sizeof( s_szRcRmlVrDo ) - 1, "%s", args[0].Get<Rml::String>().c_str() );
	} );
	model.BindEventCallback( "show", []( Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args )
	{
		if ( args.empty() )
			return;
		s_RcRmlVrPage = args[0].Get<Rml::String>();
		gEngfuncs.pfnPlaySoundByName( "ui/3d_click.wav", 0.5f );
	} );
	model.BindEventCallback( "set", []( Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args )
	{
		if ( args.size() == 2 )
			RcRml_VrSet( args[0].Get<Rml::String>(), args[1].Get<float>() );
	} );
	model.BindEventCallback( "step", []( Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args )
	{
		if ( args.size() != 4 )
			return;
		const Rml::String name = args[0].Get<Rml::String>();
		cvar_t *c = gEngfuncs.pfnGetCvarPointer( ( "rc_vr_" + name ).c_str() );
		if ( !c )
			return;
		// to the nearest hundredth, so steps of 0.1 come back to where they began
		float value = floorf( ( c->value + args[1].Get<float>() ) * 100 + 0.5f ) / 100;
		RcRml_VrSet( name, value < args[2].Get<float>() ? args[2].Get<float>() : value > args[3].Get<float>() ? args[3].Get<float>() : value );
	} );
	s_RcRmlVrModel = model.GetModelHandle();
}

//-----------------------------------------------------------------------------
// the panel: the whole screen, drawn with RmlUi, VGUI1's mouse handed on
//-----------------------------------------------------------------------------
static CRcRmlSystem		s_RcRmlSystem;
static CRcRmlFiles		s_RcRmlFiles;
static CRcRmlRender		s_RcRmlRender;
static CRcRmlEvents		s_RcRmlEvents;
static bool				s_bRcRmlUp;			// Rml::Initialise ran
static Rml::Context		*s_pRcRmlContext;
static Rml::DataModelHandle	s_RcRmlCvarModel;
static Rml::DataModelHandle	s_RcRmlCampModel;	// B605
static Rml::DataModelHandle	s_RcRmlCampsModel;	// B615
static Rml::ElementDocument	*s_pRcRmlCampDoc;	// B605: the campaign menu's page that shows

// B606: the pages the campaign's scripts opened for this player
struct RcRmlScriptPage
{
	Rml::String name;	// as the script named it: shop.rml
	Rml::ElementDocument *doc;
	bool cursor;		// used with the mouse; otherwise it only shows over the game
};
static Rml::Vector<RcRmlScriptPage>	s_RcRmlPages;
static Rml::ElementDocument	*s_pRcRmlDoc;
static char				s_szRcRmlPage[128];
static bool				s_bRcRmlDebugger;

static int RcRmlMods( void )
{
	int m = 0;
	if ( GetKeyState( VK_CONTROL ) & 0x8000 )
		m |= Rml::Input::KM_CTRL;
	if ( GetKeyState( VK_SHIFT ) & 0x8000 )
		m |= Rml::Input::KM_SHIFT;
	if ( GetKeyState( VK_MENU ) & 0x8000 )
		m |= Rml::Input::KM_ALT;
	return m;
}

class CRcRmlInput : public vgui::InputSignal
{
public:
	void cursorMoved( int x, int y, vgui::Panel * ) override
	{
		if ( !s_pRcRmlContext )
			return;
		s_pRcRmlContext->ProcessMouseMove( x, y, RcRmlMods() );

		// B633: the controller buzzes as the pointer comes over a button
		if ( RcVR_Active() )
		{
			static Rml::Element *s_pOver;	// only compared
			Rml::Element *over = s_pRcRmlContext->GetHoverElement();
			while ( over && over->GetTagName() != "button" )
				over = over->GetParentNode();
			if ( over && over != s_pOver )
				RcVR_Pulse( 700 );
			s_pOver = over;
		}
	}
	void cursorEntered( vgui::Panel * ) override {}
	void cursorExited( vgui::Panel * ) override
	{
		if ( s_pRcRmlContext )
			s_pRcRmlContext->ProcessMouseLeave();
	}
	void mousePressed( vgui::MouseCode code, vgui::Panel * ) override
	{
		if ( s_pRcRmlContext )
			s_pRcRmlContext->ProcessMouseButtonDown( Button( code ), RcRmlMods() );
	}
	void mouseDoublePressed( vgui::MouseCode code, vgui::Panel *panel ) override { mousePressed( code, panel ); }
	void mouseReleased( vgui::MouseCode code, vgui::Panel * ) override
	{
		if ( s_pRcRmlContext )
			s_pRcRmlContext->ProcessMouseButtonUp( Button( code ), RcRmlMods() );
	}
	// B616: VGUI1 gives the wheel to another panel than this one; RcRml_Key takes it from the engine's key events
	void mouseWheeled( int, vgui::Panel * ) override {}
	void keyPressed( vgui::KeyCode, vgui::Panel * ) override {}
	void keyTyped( vgui::KeyCode, vgui::Panel * ) override {}
	void keyReleased( vgui::KeyCode, vgui::Panel * ) override {}
	void keyFocusTicked( vgui::Panel * ) override {}

private:
	static int Button( vgui::MouseCode code )
	{
		return code == vgui::MOUSE_RIGHT ? 1 : code == vgui::MOUSE_MIDDLE ? 2 : 0;
	}
};

static void RcRml_Paint( void );

class CRcRmlPanel : public vgui::Panel
{
public:
	CRcRmlPanel() : vgui::Panel( 0, 0, ScreenWidth, ScreenHeight )
	{
		setPaintBackgroundEnabled( false );
		addInputSignal( &m_Input );
	}

protected:
	void paintBackground() override {}
	void paint() override { RcRml_Paint(); }

private:
	CRcRmlInput m_Input;
};

static CRcRmlPanel	*s_pRcRmlPanel;
static vgui::Panel	*s_pRcRmlParent;

static bool RcRml_Start( void )
{
	if ( s_bRcRmlUp )
		return s_pRcRmlContext != NULL;
	s_bRcRmlUp = true;

	Rml::SetSystemInterface( &s_RcRmlSystem );
	Rml::SetFileInterface( &s_RcRmlFiles );
	Rml::SetRenderInterface( &s_RcRmlRender );
	if ( !Rml::Initialise() )
	{
		gEngfuncs.Con_Printf( "RmlUi: could not start\n" );
		return false;
	}
	Rml::Factory::RegisterEventListenerInstancer( &s_RcRmlEvents );
	Rml::LoadFontFace( RC_RML_FONTS "Inter-Regular-recof.ttf", true );
	Rml::LoadFontFace( RC_RML_FONTS "Inter-SemiBold-recof.ttf", "Inter", Rml::Style::FontStyle::Normal, (Rml::Style::FontWeight)600 );	// font-weight: 600
	// B620: the HUD's text (rc_hudtext.cpp), Liberation Sans: Arial's metrics, as the bitmap fonts are Arial
	Rml::LoadFontFace( RC_RML_FONTS "LiberationSans-Regular.ttf", false );
	Rml::LoadFontFace( RC_RML_FONTS "LiberationSans-Bold.ttf", false );

	s_pRcRmlContext = Rml::CreateContext( "recof", Rml::Vector2i( ScreenWidth, ScreenHeight ) );
	if ( !s_pRcRmlContext )
		return false;
	Rml::Debugger::Initialise( s_pRcRmlContext );

	if ( Rml::DataModelConstructor model = s_pRcRmlContext->CreateDataModel( "cvars" ) )
	{
		RcRml_BindCvars( model );
		s_RcRmlCvarModel = model.GetModelHandle();
	}

	// B605: a campaign menu's model: the campaign, its save slots and the same settings
	if ( Rml::DataModelConstructor model = s_pRcRmlContext->CreateDataModel( "campaign" ) )
	{
		if ( auto slot = model.RegisterStruct<RcRmlSlot>() )
		{
			slot.RegisterMember( "number", &RcRmlSlot::number );
			slot.RegisterMember( "used", &RcRmlSlot::used );
			slot.RegisterMember( "text", &RcRmlSlot::text );
		}
		model.RegisterArray<Rml::Vector<RcRmlSlot>>();
		model.Bind( "slots", &s_RcRmlSlots );
		model.BindFunc( "title", []( Rml::Variant &v ) { v = Rml::String( s_RcRmlCamp.szTitle ); } );
		model.BindFunc( "author", []( Rml::Variant &v ) { v = Rml::String( s_RcRmlCamp.szAuthor ); } );
		model.BindFunc( "folder", []( Rml::Variant &v ) { v = Rml::String( s_RcRmlCamp.szFolder ); } );
		model.BindFunc( "first_map", []( Rml::Variant &v ) { v = Rml::String( s_RcRmlCamp.szFirstMap ); } );
		model.BindFunc( "has_saves", []( Rml::Variant &v )
		{
			bool any = false;
			for ( const RcRmlSlot &slot : s_RcRmlSlots )
				any = any || slot.used;
			v = any;
		} );
		RcRml_BindCvars( model );
		s_RcRmlCampModel = model.GetModelHandle();
	}

	// B615: the Custom Campaign browser: the campaigns, the selected one, and what its buttons do
	if ( Rml::DataModelConstructor model = s_pRcRmlContext->CreateDataModel( "campaigns" ) )
	{
		if ( auto entry = model.RegisterStruct<RcRmlCampEntry>() )
		{
			entry.RegisterMember( "index", &RcRmlCampEntry::index );
			entry.RegisterMember( "title", &RcRmlCampEntry::title );
			entry.RegisterMember( "author", &RcRmlCampEntry::author );
			entry.RegisterMember( "version", &RcRmlCampEntry::version );
			entry.RegisterMember( "about", &RcRmlCampEntry::about );
			entry.RegisterMember( "icon", &RcRmlCampEntry::icon );
			entry.RegisterMember( "thumb", &RcRmlCampEntry::thumb );
			entry.RegisterMember( "needs", &RcRmlCampEntry::needs );
			entry.RegisterMember( "website", &RcRmlCampEntry::website );
			entry.RegisterMember( "saves", &RcRmlCampEntry::saves );
			entry.RegisterMember( "menu", &RcRmlCampEntry::menu );
		}
		model.RegisterArray<Rml::Vector<RcRmlCampEntry>>();
		model.Bind( "list", &s_RcRmlCamps );
		model.Bind( "cur", &s_RcRmlCampCur );
		model.Bind( "sel", &s_iRcRmlCampSel );
		model.BindEventCallback( "select", []( Rml::DataModelHandle, Rml::Event &, const Rml::VariantList &args )
			{ RcRml_BrowserEvent( "select", args.empty() ? -1 : args[0].Get<int>() ); } );
		model.BindEventCallback( "play", []( Rml::DataModelHandle, Rml::Event &, const Rml::VariantList & ) { strcpy( s_szRcRmlBrowserDo, "play" ); } );
		model.BindEventCallback( "load", []( Rml::DataModelHandle, Rml::Event &, const Rml::VariantList & ) { strcpy( s_szRcRmlBrowserDo, "load" ); } );
		model.BindEventCallback( "back", []( Rml::DataModelHandle, Rml::Event &, const Rml::VariantList & ) { strcpy( s_szRcRmlBrowserDo, "back" ); } );
		model.BindEventCallback( "website", []( Rml::DataModelHandle, Rml::Event &, const Rml::VariantList & ) { strcpy( s_szRcRmlBrowserDo, "web" ); } );
		s_RcRmlCampsModel = model.GetModelHandle();
	}
	if ( RcVR_Active() )
		RcRml_VrModel( s_pRcRmlContext );	// B633

	// play, load and back close the page, which must not happen inside RmlUi's handling of the click that asked for
	// it (the click's data expression still runs): RcRml_Frame does them on the next frame
	return true;
}

// the screen is 1080 lines high for a page's dp units
static void RcRml_Fit( void )
{
	const Rml::Vector2i size( ScreenWidth, ScreenHeight );
	if ( s_pRcRmlContext->GetDimensions() != size )
		s_pRcRmlContext->SetDimensions( size );
	s_pRcRmlContext->SetDensityIndependentPixelRatio( ScreenHeight / 1080.0f );
	if ( s_pRcRmlPanel )
		s_pRcRmlPanel->setBounds( 0, 0, ScreenWidth, ScreenHeight );
}

static void RcRml_Paint( void )
{
	if ( !s_pRcRmlContext )
		return;
	RcRml_Fit();
	if ( s_RcRmlCvarModel )
		s_RcRmlCvarModel.DirtyAllVariables();
	if ( s_RcRmlCampModel )
		s_RcRmlCampModel.DirtyAllVariables();
	if ( s_RcRmlVrModel && s_bRcRmlVr )
		s_RcRmlVrModel.DirtyAllVariables();
	s_pRcRmlContext->Update();
	s_RcRmlRender.Begin( ScreenWidth, ScreenHeight );
	s_pRcRmlContext->Render();
	s_RcRmlRender.End();
}

// TeamFortressViewport::UpdateCursorState: a page needs the mouse cursor (a script's page without the cursor only
// shows over the game, B606)
bool RcRml_Visible( void )
{
	if ( !s_pRcRmlPanel || s_pRcRmlParent != gViewPort || !s_pRcRmlPanel->isVisible() )
		return false;
	if ( s_pRcRmlDoc || s_pRcRmlCampDoc )
		return true;
	for ( const RcRmlScriptPage &page : s_RcRmlPages )
	{
		if ( page.cursor )
			return true;
	}
	return false;
}

static void RcRml_Show( bool bShow )
{
	if ( !gViewPort )
		return;
	if ( s_pRcRmlDoc || s_pRcRmlCampDoc || !s_RcRmlPages.empty() )
		bShow = true;	// B606: something else still shows
	if ( s_pRcRmlPanel && s_pRcRmlParent != gViewPort )
		s_pRcRmlPanel = NULL;	// a new viewport took the old one with it
	if ( !s_pRcRmlPanel )
	{
		s_pRcRmlPanel = new CRcRmlPanel();
		s_pRcRmlParent = gViewPort;
	}
	// set again on each show, so it is the viewport's last child: over every other VGUI1 screen
	s_pRcRmlPanel->setParent( NULL );
	if ( bShow )
		s_pRcRmlPanel->setParent( gViewPort );
	s_pRcRmlPanel->setVisible( bShow );
	gViewPort->UpdateCursorState();
}

static void RcRml_CloseDoc( void )
{
	if ( s_pRcRmlDoc )
	{
		s_pRcRmlDoc->Close();
		s_pRcRmlDoc = NULL;
	}
	s_bRcRmlBrowser = false;	// B615
	s_bRcRmlVr = s_bRcRmlVrGame = false;	// B633
}

static void RcRml_Open( const char *pszPage )
{
	if ( !RcRml_Start() )
		return;
	RcRml_Fit();
	RcRml_CloseDoc();
	s_pRcRmlDoc = s_pRcRmlContext->LoadDocument( pszPage );
	if ( !s_pRcRmlDoc )
	{
		gEngfuncs.Con_Printf( "rml_open: could not open %s\n", pszPage );
		RcRml_Show( false );
		return;
	}
	strncpy( s_szRcRmlPage, pszPage, sizeof( s_szRcRmlPage ) - 1 );
	s_pRcRmlDoc->Show();
	RcRml_Show( true );
}

static void RcRmlOpen_f( void )
{
	if ( gEngfuncs.Cmd_Argc() < 2 )
	{
		gEngfuncs.Con_Printf( "rml_open <page>: opens an RML page, such as %s\n", RC_RML_DEMO );
		return;
	}
	RcRml_Open( gEngfuncs.Cmd_Argv( 1 ) );
}

static void RcRmlDemo_f( void )
{
	RcRml_Open( RC_RML_DEMO );
}

static void RcRmlClose_f( void )
{
	if ( s_bRcRmlBrowser )
	{
		strcpy( s_szRcRmlBrowserDo, "back" );	// B615: back to the main menu, on the next frame
		return;
	}
	if ( s_bRcRmlVr )
	{
		RcRml_VrBack();		// B633
		return;
	}
	RcRml_CloseDoc();
	if ( s_bRcRmlDebugger )
	{
		Rml::Debugger::SetVisible( false );
		s_bRcRmlDebugger = false;
	}
	if ( !s_pRcRmlCampDoc )
		RcRml_Show( false );
}

static bool RcRml_OpenCampaignPage( const char *pszFile );
static char s_szRcRmlCampPage[128];

static void RcRmlReload_f( void )
{
	if ( !s_pRcRmlDoc && !s_pRcRmlCampDoc )
	{
		gEngfuncs.Con_Printf( "rml_reload: no page is open\n" );
		return;
	}
	Rml::Factory::ClearStyleSheetCache();
	Rml::Factory::ClearTemplateCache();
	if ( s_pRcRmlCampDoc )
	{
		char page[sizeof( s_szRcRmlCampPage )];
		strcpy( page, s_szRcRmlCampPage );
		RcRml_OpenCampaignPage( page );
	}
	if ( s_pRcRmlDoc )
	{
		char page[sizeof( s_szRcRmlPage )];
		strcpy( page, s_szRcRmlPage );
		RcRml_Open( page );
	}
}

static void RcRmlDebug_f( void )
{
	if ( !s_pRcRmlDoc && !s_pRcRmlCampDoc )
	{
		gEngfuncs.Con_Printf( "rml_debug: open a page first (rml_demo)\n" );
		return;
	}
	s_bRcRmlDebugger = !s_bRcRmlDebugger;
	Rml::Debugger::SetVisible( s_bRcRmlDebugger );
}


//-----------------------------------------------------------------------------
// B605: a campaign's own menu. A campaign in cryoffear/custom/<folder>/ that has resource/rml/menu.rml shows that page
// when it is picked in Custom Campaign (CGameMenu::ActionSignal) or opened by rc_campaign_menu <folder> (the
// launcher's Play beside a campaign). While it shows, the campaign's folder is read first for the page's files, its
// music and its sounds (RcCampaign_SetMenuFolder), and the data model "campaign" holds its title, author, first map
// and save slots with the settings of "cvars". Its buttons run only these actions, never console commands:
//   newgame [1-4]	a new game at that difficulty (1 easy to 4 nightmare), or the game's difficulty screen without one
//   load <1-5>		loads a slot of the campaign's own;  loadmenu: the game's Load screen with its slots
//   options		the game's options;  quit: quits the game
//   page <file>	another page of the campaign's resource/rml folder
//   music <file>	plays mp3/<file> in a loop;  stopmusic;  sound <file>: plays sound/<file>
//   back			back to ReCoF's menu (Escape too)
// A page that cannot be read leaves the game's own way in place (the difficulty screen).
//-----------------------------------------------------------------------------
static char s_szRcRmlPending[RC_CAMPAIGN_FOLDER];	// rc_campaign_menu waiting for the main menu

// a page read from a campaign's folder, whatever opened it: its events are actions, never commands (its onload too,
// which runs before LoadDocument returns)
static bool RcRml_IsCampaignDoc( Rml::ElementDocument *doc )
{
	return doc && !doc->GetSourceURL().compare( 0, 7, "custom/" );
}

// a file name inside the campaign: no drive, no parent folder, not absolute
static bool RcRml_PlainName( const char *psz )
{
	return psz[0] && psz[0] != '/' && psz[0] != '\\' && !strchr( psz, ':' ) && !strstr( psz, ".." ) && strlen( psz ) < 96;
}

static void RcRml_ReadSlots( void )
{
	s_RcRmlSlots.clear();
	for ( int slot = 1; slot <= 5; slot++ )
	{
		RcRmlSlot s;
		s.number = slot;
		char szPath[MAX_PATH];
		_snprintf( szPath, sizeof( szPath ) - 1, "%s/SAVE/%s_saveinfo%d.cof", gEngfuncs.pfnGetGameDirectory(), s_RcRmlCamp.szKey, slot );
		szPath[sizeof( szPath ) - 1] = 0;
		if ( FILE *f = fopen( szPath, "rb" ) )
		{
			char line[256] = "";
			while ( fgets( line, sizeof( line ), f ) )
			{
				line[strcspn( line, "\r\n" )] = 0;
				if ( line[0] )
					s.text = line;	// the last line, as the Load screen shows it
			}
			fclose( f );
			s.used = true;
		}
		s_RcRmlSlots.push_back( s );
	}
}

// closes the campaign menu; bBack shows ReCoF's menu again (back, Escape), otherwise the game goes on to what the
// action started
static void RcRml_CampaignClose( bool bBack )
{
	if ( s_pRcRmlCampDoc )
		s_pRcRmlCampDoc->Close();
	s_pRcRmlCampDoc = NULL;
	s_szRcRmlFolder[0] = 0;
	RcCampaign_SetMenuFolder( "" );
	if ( !s_pRcRmlDoc )
		RcRml_Show( false );
	if ( bBack && gViewPort && gViewPort->m_pGameMenu_guess )
	{
		gViewPort->m_pGameMenu_guess->setVisible( true );	// with ReCoF's menu music again
		gViewPort->UpdateCursorState();
	}
}

static bool RcRml_OpenCampaignPage( const char *pszFile )
{
	if ( !RcRml_PlainName( pszFile ) || !RcRml_Start() )
		return false;
	RcRml_Fit();
	char szPath[256];
	_snprintf( szPath, sizeof( szPath ) - 1, "custom/%s/resource/rml/%s", s_RcRmlCamp.szFolder, pszFile );
	szPath[sizeof( szPath ) - 1] = 0;
	Rml::ElementDocument *doc = s_pRcRmlContext->LoadDocument( szPath );
	if ( !doc )
	{
		gEngfuncs.Con_Printf( "Campaign menu: could not open %s\n", szPath );
		return false;
	}
	if ( s_pRcRmlCampDoc )
		s_pRcRmlCampDoc->Close();
	s_pRcRmlCampDoc = doc;
	strncpy( s_szRcRmlCampPage, pszFile, sizeof( s_szRcRmlCampPage ) - 1 );
	s_szRcRmlCampPage[sizeof( s_szRcRmlCampPage ) - 1] = 0;
	doc->Show();
	RcRml_Show( true );
	return true;
}

// the campaign's menu, if it has one: true when it shows
bool RcRml_CampaignMenu( const char *pszFolder, const char *pszKey, const char *pszFirstMap, const char *pszTitle, const char *pszAuthor )
{
	if ( !pszFolder || !pszFolder[0] || !RcRml_PlainName( pszFolder ) )
		return false;
	char szPath[MAX_PATH];
	_snprintf( szPath, sizeof( szPath ) - 1, "%s/custom/%s/resource/rml/menu.rml", gEngfuncs.pfnGetGameDirectory(), pszFolder );
	szPath[sizeof( szPath ) - 1] = 0;
	if ( GetFileAttributesA( szPath ) == INVALID_FILE_ATTRIBUTES )
		return false;

	RcRmlCampaign_t &c = s_RcRmlCamp;
	_snprintf( c.szFolder, sizeof( c.szFolder ) - 1, "%s", pszFolder );
	_snprintf( c.szKey, sizeof( c.szKey ) - 1, "%s", pszKey ? pszKey : "" );
	_snprintf( c.szFirstMap, sizeof( c.szFirstMap ) - 1, "%s", pszFirstMap ? pszFirstMap : "" );
	_snprintf( c.szTitle, sizeof( c.szTitle ) - 1, "%s", pszTitle ? pszTitle : "" );
	_snprintf( c.szAuthor, sizeof( c.szAuthor ) - 1, "%s", pszAuthor ? pszAuthor : "" );
	strcpy( s_szRcRmlFolder, c.szFolder );
	RcCampaign_SetMenuFolder( c.szFolder );
	RcRml_ReadSlots();
	if ( !RcRml_OpenCampaignPage( "menu.rml" ) )
	{
		s_szRcRmlFolder[0] = 0;
		RcCampaign_SetMenuFolder( "" );
		return false;
	}
	return true;
}

// the difficulty screen of the game, with this campaign picked (newgame without a difficulty, or no menu page)
static void RcRml_CampaignDifficulty( void )
{
	if ( !gViewPort || !gViewPort->m_pGameMenu_guess || !gViewPort->m_pDifficulty_guess )
		return;
	gViewPort->m_pGameMenu_guess->m_pszCampaign_guess = s_RcRmlCamp.szFirstMap;
	RcCampaign_Pick( s_RcRmlCamp.szFolder, s_RcRmlCamp.szKey );
	gViewPort->m_pGameMenu_guess->setVisible( false );
	gViewPort->m_pDifficulty_guess->setVisible( true );
	gViewPort->UpdateCursorState();
}

static void RcRml_CampaignAction( const Rml::String &line )
{
	char szVerb[32] = "", szArg[128] = "";
	sscanf( line.c_str(), "%31s %127[^\n]", szVerb, szArg );
	const int n = atoi( szArg );

	if ( !strcmp( szVerb, "newgame" ) )
	{
		if ( !szArg[0] )
		{
			RcRml_CampaignClose( false );
			RcRml_CampaignDifficulty();
			return;
		}
		if ( n < 1 || n > 4 || !s_RcRmlCamp.szFirstMap[0] )
			return;
		char szCmd[128];
		_snprintf( szCmd, sizeof( szCmd ) - 1, "campaign %s", s_RcRmlCamp.szFirstMap );
		szCmd[sizeof( szCmd ) - 1] = 0;
		gEngfuncs.pfnServerCmd( szCmd );
		RcCampaign_Pick( s_RcRmlCamp.szFolder, s_RcRmlCamp.szKey );
		RcCampaign_Apply();	// the campaign's folder in the search path at its first map (B575)
		_snprintf( szCmd, sizeof( szCmd ) - 1, "skillset %d", n );
		gEngfuncs.pfnServerCmd( szCmd );
		RcRml_CampaignClose( false );
		if ( strstr( gEngfuncs.pfnGetLevelName(), "game_menu" ) )
			IrrKlangStop_guess( 1 );
	}
	else if ( !strcmp( szVerb, "load" ) )
	{
		if ( n < 1 || n > 5 || (int)s_RcRmlSlots.size() < n || !s_RcRmlSlots[n - 1].used )
			return;
		char szCmd[80];
		RcCampaign_Pick( s_RcRmlCamp.szFolder, s_RcRmlCamp.szKey );
		RcCampaign_Apply();
		_snprintf( szCmd, sizeof( szCmd ) - 1, "cofload %d %s", n, s_RcRmlCamp.szKey );
		szCmd[sizeof( szCmd ) - 1] = 0;
		gEngfuncs.pfnServerCmd( szCmd );
		RcRml_CampaignClose( false );
	}
	else if ( !strcmp( szVerb, "loadmenu" ) )
	{
		CSaveLoad *p = gViewPort ? gViewPort->m_pSaveLoad_guess : NULL;
		if ( !p )
			return;
		RcRml_CampaignClose( false );
		RcCampaign_Pick( s_RcRmlCamp.szFolder, s_RcRmlCamp.szKey );	// the Load screen shows its slots (B575)
		if ( gViewPort->m_pGameMenu_guess )
			gViewPort->m_pGameMenu_guess->setVisible( false );
		p->m_flSlot1ClickTime_guess = p->m_flSlot2ClickTime_guess = p->m_flSlot3ClickTime_guess = 0;
		p->m_flSlot4ClickTime_guess = p->m_flSlot5ClickTime_guess = 0;
		p->m_iMode_guess = 1;
		p->ReadAllSlots_guess();
		p->setVisible( true );
		gViewPort->UpdateCursorState();
		gEngfuncs.pfnServerCmd( "freeze 1024" );
	}
	else if ( !strcmp( szVerb, "options" ) )
		gEngfuncs.pfnServerCmd( "optionshack 2" );	// as the menu's Options (B617: 0 is Join Server's, which B605 sent)
	else if ( !strcmp( szVerb, "quit" ) )
		gEngfuncs.pfnClientCmd( "quit" );
	else if ( !strcmp( szVerb, "page" ) )
		RcRml_OpenCampaignPage( szArg );
	else if ( !strcmp( szVerb, "music" ) && RcRml_PlainName( szArg ) )
	{
		IrrKlangSetLoop_guess( true );
		IrrKlangPlayMP3_guess( szArg );	// mp3/<file>, the campaign's first (RcCampaign_SetMenuFolder)
	}
	else if ( !strcmp( szVerb, "stopmusic" ) )
		IrrKlangStop_guess( 1 );
	else if ( !strcmp( szVerb, "sound" ) && RcRml_PlainName( szArg ) )
		IrrKlangPlaySFX_guess( szArg, 0, false, Vector( 0, 0, 0 ) );	// sound/<file>
	else if ( !strcmp( szVerb, "back" ) )
		RcRml_CampaignClose( true );
	else
		gEngfuncs.Con_Printf( "Campaign menu: \"%s\" is not an action a campaign page can run (docs/campaign-menus.md)\n", line.c_str() );
}

// the campaign's .custom file: its first map, title and author, as the Custom Campaign list reads them
static void RcRml_ReadManifest( const char *pszFolder, RcRmlCampaign_t &c )
{
	char szPattern[MAX_PATH];
	_snprintf( szPattern, sizeof( szPattern ) - 1, "%s/custom/%s/maps/*.custom", gEngfuncs.pfnGetGameDirectory(), pszFolder );
	szPattern[sizeof( szPattern ) - 1] = 0;
	WIN32_FIND_DATAA fd;
	HANDLE h = FindFirstFileA( szPattern, &fd );
	if ( h == INVALID_HANDLE_VALUE )
		return;
	FindClose( h );
	char szRel[MAX_PATH];
	_snprintf( szRel, sizeof( szRel ) - 1, "custom/%s/maps/%s", pszFolder, fd.cFileName );
	szRel[sizeof( szRel ) - 1] = 0;
	char *pFile = (char *)gEngfuncs.COM_LoadFile( szRel, 5, NULL );
	if ( !pFile )
		return;
	char token[1024];
	for ( char *p = gEngfuncs.COM_ParseFile( pFile, token ); p; p = gEngfuncs.COM_ParseFile( p, token ) )
	{
		char *pszOut = !stricmp( token, "firstmap" ) ? c.szFirstMap : !stricmp( token, "description" ) ? c.szTitle :
			!stricmp( token, "author" ) ? c.szAuthor : NULL;
		if ( !pszOut )
			continue;
		p = gEngfuncs.COM_ParseFile( p, token );
		if ( !p )
			break;
		strncpy( pszOut, token, 63 );
		pszOut[63] = 0;
	}
	c.szFirstMap[strcspn( c.szFirstMap, " ;\"\r\n\t%" )] = 0;	// as B591
	gEngfuncs.COM_FreeFile( pFile );
}

//-----------------------------------------------------------------------------
// B615: the Custom Campaign browser. ReCoF's page resource/rml/campaigns.rml lists the campaigns CGameMenu reads (maps/
// and custom/), each with what its .custom file gives besides the first map, title (description) and author:
//   "icon"       a small square picture        "thumbnail"  a 16:9 picture
//   "about"      a few lines on the campaign   "version"    its version
//   "recof"      the oldest ReCoF it needs     "website"    a link, http or https (B628)
//   "banner"     the same as "thumbnail", the name the campaigns plan gave it (B628)
// The pictures are TGA, PNG, JPG or BMP files of the campaign's folder (of cryoffear/ for a campaign in maps/). Play
// does what picking a campaign in the old list did (its own menu, or the game's difficulty screen); Load game opens
// the Load screen with its slots; Back and Escape go back to the main menu.
//-----------------------------------------------------------------------------

// latin-1 text of a .custom file as UTF-8 for RmlUi
static Rml::String RcRml_Latin1( const char *psz )
{
	Rml::String out;
	for ( const unsigned char *p = (const unsigned char *)psz; *p; p++ )
	{
		if ( *p < 0x80 )
			out += (char)*p;
		else
		{
			out += (char)( 0xC0 | ( *p >> 6 ) );
			out += (char)( 0x80 | ( *p & 0x3F ) );
		}
	}
	return out;
}

// a picture's path from a .custom file: relative, no "..", no drive, one of the picture types; empty otherwise
static Rml::String RcRml_CampPicture( const campaign_t_guess &c, const char *pszValue )
{
	if ( !pszValue[0] || strstr( pszValue, ".." ) || strchr( pszValue, ':' ) || pszValue[0] == '/' || pszValue[0] == '\\' ||
		strlen( pszValue ) > 120 )
		return Rml::String();
	const char *pszExt = strrchr( pszValue, '.' );
	if ( !pszExt || ( stricmp( pszExt, ".tga" ) && stricmp( pszExt, ".png" ) && stricmp( pszExt, ".jpg" ) && stricmp( pszExt, ".jpeg" ) &&
		stricmp( pszExt, ".bmp" ) ) )
		return Rml::String();
	char szUrl[256];
	if ( c.szFolder[0] )
		_snprintf( szUrl, sizeof( szUrl ) - 1, "/custom/%s/%s", c.szFolder, pszValue );
	else
		_snprintf( szUrl, sizeof( szUrl ) - 1, "/%s", pszValue );
	szUrl[sizeof( szUrl ) - 1] = 0;
	for ( char *p = szUrl; *p; p++ )
		if ( *p == '\\' )
			*p = '/';
	// only a file that is there, so a missing one leaves the place empty instead of a warning each frame
	char szFile[MAX_PATH];
	_snprintf( szFile, sizeof( szFile ) - 1, "%s%s", gEngfuncs.pfnGetGameDirectory(), szUrl );
	szFile[sizeof( szFile ) - 1] = 0;
	if ( GetFileAttributesA( szFile ) == INVALID_FILE_ATTRIBUTES )
		return Rml::String();
	return szUrl;
}

// B628: is version a (a "recof" key) newer than b (this build)? Up to three numbers each; what follows them (-beta.1)
// does not count, so a campaign made with a beta of a version is playable in that version
static bool RcRml_VersionNewer( const char *a, const char *b )
{
	for ( int i = 0; i < 3; i++ )
	{
		int x = atoi( a ), y = atoi( b );
		if ( x != y )
			return x > y;
		while ( *a >= '0' && *a <= '9' )
			a++;
		while ( *b >= '0' && *b <= '9' )
			b++;
		a += *a == '.';
		b += *b == '.';
	}
	return false;
}

// B628: a "website" value the browser may open: http:// or https://, then only the characters of an address
static bool RcRml_WebsiteOk( const char *psz )
{
	if ( strnicmp( psz, "https://", 8 ) && strnicmp( psz, "http://", 7 ) )
		return false;
	if ( strlen( psz ) > 200 )
		return false;
	for ( const unsigned char *p = (const unsigned char *)psz; *p; p++ )
	{
		if ( *p <= ' ' || *p >= 0x7F || strchr( "\"<>\\^`{|}", *p ) )
			return false;
	}
	return true;
}

static void RcRml_CampEntry( const campaign_t_guess &c, int index, RcRmlCampEntry &e )
{
	e.index = index;
	e.title = RcRml_Latin1( c.szDescription[0] ? c.szDescription : c.szFolder[0] ? c.szFolder : c.szFirstMap );
	e.author = RcRml_Latin1( c.szAuthor );
	e.saves = RcCampaign_SaveCount( c.szKey ) > 0;
	if ( c.szFolder[0] )
	{
		char szMenu[MAX_PATH];
		_snprintf( szMenu, sizeof( szMenu ) - 1, "%s/custom/%s/resource/rml/menu.rml", gEngfuncs.pfnGetGameDirectory(), c.szFolder );
		szMenu[sizeof( szMenu ) - 1] = 0;
		e.menu = GetFileAttributesA( szMenu ) != INVALID_FILE_ATTRIBUTES;
	}

	char *pFile = c.szRcFile[0] ? (char *)gEngfuncs.COM_LoadFile( (char *)c.szRcFile, 5, NULL ) : NULL;
	if ( !pFile )
		return;
	char token[1024];
	for ( char *p = gEngfuncs.COM_ParseFile( pFile, token ); p; p = gEngfuncs.COM_ParseFile( p, token ) )
	{
		char szKey[32];
		strncpy( szKey, token, sizeof( szKey ) - 1 );
		szKey[sizeof( szKey ) - 1] = 0;
		const bool bKnown = !stricmp( szKey, "icon" ) || !stricmp( szKey, "thumbnail" ) || !stricmp( szKey, "about" ) ||
			!stricmp( szKey, "version" ) || !stricmp( szKey, "recof" ) || !stricmp( szKey, "website" ) || !stricmp( szKey, "banner" );
		if ( !bKnown )
			continue;
		p = gEngfuncs.COM_ParseFile( p, token );
		if ( !p )
			break;
		if ( !stricmp( szKey, "icon" ) )
			e.icon = RcRml_CampPicture( c, token );
		else if ( !stricmp( szKey, "thumbnail" ) )
			e.thumb = RcRml_CampPicture( c, token );
		else if ( !stricmp( szKey, "banner" ) )
		{
			if ( e.thumb.empty() )
				e.thumb = RcRml_CampPicture( c, token );
		}
		else if ( !stricmp( szKey, "recof" ) )
		{
			token[31] = 0;
			if ( RcRml_VersionNewer( token, RECOF_VERSION ) )
				e.needs = RcRml_Latin1( token );
		}
		else if ( !stricmp( szKey, "website" ) )
		{
			if ( RcRml_WebsiteOk( token ) )
				e.website = token;
		}
		else if ( !stricmp( szKey, "about" ) )
		{
			token[600] = 0;
			e.about = RcRml_Latin1( token );
		}
		else if ( !stricmp( szKey, "version" ) )
		{
			token[31] = 0;
			e.version = RcRml_Latin1( token );
		}
	}
	gEngfuncs.COM_FreeFile( pFile );
}

static void RcRml_BrowserSelect( int n )
{
	if ( n < 0 || n >= (int)s_RcRmlCamps.size() )
		return;
	s_iRcRmlCampSel = n;
	s_RcRmlCampCur = s_RcRmlCamps[n];
	s_RcRmlCampsModel.DirtyVariable( "sel" );
	s_RcRmlCampsModel.DirtyVariable( "cur" );
}

static void RcRml_BrowserClose( bool bBack )
{
	RcRml_CloseDoc();
	if ( !s_pRcRmlCampDoc )
		RcRml_Show( false );
	if ( bBack && gViewPort && gViewPort->m_pGameMenu_guess )
	{
		gViewPort->m_pGameMenu_guess->setVisible( true );
		gViewPort->UpdateCursorState();
	}
}

static void RcRml_BrowserEvent( const char *pszVerb, int n )
{
	CGameMenu *pMenu = gViewPort ? gViewPort->m_pGameMenu_guess : NULL;
	if ( !s_bRcRmlBrowser || !pMenu )
		return;
	if ( !strcmp( pszVerb, "select" ) )
	{
		RcRml_BrowserSelect( n );
		gEngfuncs.pfnPlaySoundByName( "ui/3d_click.wav", 0.3f );
		return;
	}
	if ( !strcmp( pszVerb, "back" ) )
	{
		gEngfuncs.pfnPlaySoundByName( "ui/3d_click.wav", 0.5f );
		RcRml_BrowserClose( true );
		return;
	}

	const int index = s_RcRmlCampCur.index;
	if ( index < 0 || index >= MAX_CAMPAIGNS_guess || !pMenu->m_Campaigns_guess[index].bValid )
		return;
	const campaign_t_guess &c = pMenu->m_Campaigns_guess[index];
	gEngfuncs.pfnPlaySoundByName( "ui/3d_click.wav", 0.5f );

	if ( !strcmp( pszVerb, "web" ) )
	{
		// B628: the campaign's website in the player's browser (RcRml_WebsiteOk checked it when the list was read)
		if ( !s_RcRmlCampCur.website.empty() )
			ShellExecuteA( NULL, "open", s_RcRmlCampCur.website.c_str(), NULL, NULL, SW_SHOWNORMAL );
		return;
	}

	if ( !strcmp( pszVerb, "play" ) )
	{
		// as a pick in the old list (CGameMenu::ActionSignal): its own menu, or the difficulty screen
		RcRml_BrowserClose( false );
		if ( RcRml_CampaignMenu( c.szFolder, c.szKey, c.szFirstMap, c.szDescription, c.szAuthor ) )
			return;
		if ( gViewPort->m_pDifficulty_guess )
		{
			pMenu->m_pszCampaign_guess = pMenu->m_Campaigns_guess[index].szFirstMap;
			RcCampaign_Pick( c.szFolder, c.szKey );
			gViewPort->m_pDifficulty_guess->setVisible( true );
			gViewPort->UpdateCursorState();
		}
		else
			RcRml_BrowserClose( true );
	}
	else if ( !strcmp( pszVerb, "load" ) && s_RcRmlCampCur.saves )
	{
		CSaveLoad *p = gViewPort->m_pSaveLoad_guess;
		if ( !p )
			return;
		RcRml_BrowserClose( false );
		RcCampaign_Pick( c.szFolder, c.szKey );	// the Load screen shows its slots (B575)
		p->m_flSlot1ClickTime_guess = p->m_flSlot2ClickTime_guess = p->m_flSlot3ClickTime_guess = 0;
		p->m_flSlot4ClickTime_guess = p->m_flSlot5ClickTime_guess = 0;
		p->m_iMode_guess = 1;
		p->ReadAllSlots_guess();
		p->setVisible( true );
		gViewPort->UpdateCursorState();
		gEngfuncs.pfnServerCmd( "freeze 1024" );
	}
}

bool RcRml_CampaignBrowser( void )
{
	CGameMenu *pMenu = gViewPort ? gViewPort->m_pGameMenu_guess : NULL;
	if ( !pMenu || !RcRml_Start() )
		return false;

	pMenu->ReadCampaigns_guess();
	s_RcRmlCamps.clear();
	for ( int i = 0; i < MAX_CAMPAIGNS_guess; i++ )
	{
		if ( !pMenu->m_Campaigns_guess[i].bValid )
			continue;
		RcRmlCampEntry e;
		RcRml_CampEntry( pMenu->m_Campaigns_guess[i], i, e );
		s_RcRmlCamps.push_back( e );
	}
	s_iRcRmlCampSel = -1;
	s_RcRmlCampCur = RcRmlCampEntry();
	s_RcRmlCampsModel.DirtyVariable( "list" );
	RcRml_BrowserSelect( 0 );
	if ( s_RcRmlCamps.empty() )
	{
		s_RcRmlCampsModel.DirtyVariable( "sel" );
		s_RcRmlCampsModel.DirtyVariable( "cur" );
	}

	RcRml_Open( "resource/rml/campaigns.rml" );
	if ( !s_pRcRmlDoc )
		return false;
	s_bRcRmlBrowser = true;
	pMenu->setVisible( false );
	gViewPort->UpdateCursorState();
	return true;
}

// B618: rc_gameui_up, sent by GameUI.dll as it shows (CGameUI::ActivateGameUI). hw.dll's BaseUI takes every press of
// Escape before the client (CBaseUI::Key_Event toggles GameUI), so Escape never reached a page: GameUI's menu came up
// over it and the page stayed open behind, with the main menu hidden. A page of the main menu (the campaign browser,
// a campaign's menu, ReCoF's own pages) goes back to the main menu then, so closing GameUI's menu shows it; the
// scripts' pages stay, the game being paused under GameUI
static void RcRmlGameUIUp_f( void )
{
	if ( s_bRcRmlVr )
	{
		// B633: on the menu it stays behind GameUI's windows; in a level GameUI keeps the pause and ends it
		if ( s_bRcRmlVrGame )
		{
			RcRml_CloseDoc();
			RcRml_Show( false );
		}
	}
	else if ( s_bRcRmlBrowser )
		RcRml_BrowserClose( true );
	else if ( s_pRcRmlCampDoc )
		RcRml_CampaignClose( true );
	else if ( s_pRcRmlDoc )
		RcRmlClose_f();
}

// rc_campaign_menu <folder>: the campaign's menu as soon as ReCoF's main menu shows (a launch option of the launcher)
static void RcRmlCampaignMenu_f( void )
{
	const char *psz = gEngfuncs.Cmd_Argc() > 1 ? gEngfuncs.Cmd_Argv( 1 ) : "";
	if ( !RcRml_PlainName( psz ) || strlen( psz ) >= sizeof( s_szRcRmlPending ) )
	{
		gEngfuncs.Con_Printf( "rc_campaign_menu <folder in cryoffear/custom>\n" );
		return;
	}
	strcpy( s_szRcRmlPending, psz );
}

//-----------------------------------------------------------------------------
// B633: the VR menu's page (its data model is above)
//-----------------------------------------------------------------------------
void RcCoopMenu_Open( void );		// rc_coopmenu.cpp
void RcCoopMenu_Solve( void );
bool RcCoopMenu_Visible( void );
void RcAchMenu_Open( void );		// rc_achieve.cpp
bool RcAchMenu_Visible( void );

bool RcRml_VrVisible( void )
{
	return s_bRcRmlVr && s_pRcRmlDoc && RcRml_Visible();
}

static bool RcRml_VrOpen( bool bGame )
{
	RcRml_Open( "resource/rml/vrmenu.rml" );
	if ( !s_pRcRmlDoc )
		return false;
	s_bRcRmlVr = true;
	s_bRcRmlVrGame = bGame;
	s_RcRmlVrPage = "main";
	s_szRcRmlVrDo[0] = 0;
	if ( bGame && gEngfuncs.GetMaxClients() == 1 )
		gEngfuncs.pfnClientCmd( "setpause\n" );
	return true;
}

// closes the page; bResume lets a paused level go on
static void RcRml_VrClose( bool bResume )
{
	const bool bPaused = s_bRcRmlVrGame && gEngfuncs.GetMaxClients() == 1;
	RcRml_CloseDoc();
	RcRml_Show( false );
	if ( bResume && bPaused )
		gEngfuncs.pfnClientCmd( "unpause\n" );
}

void RcRml_VrMenuGame( void )
{
	if ( s_pRcRmlDoc || s_pRcRmlCampDoc )
		return;
	RcRml_VrOpen( true );
}

bool RcRml_VrBack( void )
{
	if ( !RcRml_Visible() || !s_pRcRmlDoc )
		return false;
	if ( !s_bRcRmlVr )
	{
		RcRmlClose_f();		// the campaign browser and ReCoF's other pages
		return true;
	}
	if ( s_RcRmlVrPage != "main" )
	{
		s_RcRmlVrPage = s_RcRmlVrPage == "bind" ? "controls" : "main";
		gEngfuncs.pfnPlaySoundByName( "ui/3d_click.wav", 0.5f );
	}
	else if ( s_bRcRmlVrGame )
		RcRml_VrClose( true );
	return true;			// the main menu itself has nothing behind it
}

static void RcRml_VrDo( const char *pszDo )
{
	gEngfuncs.pfnPlaySoundByName( "ui/3d_click.wav", 0.5f );
	if ( !strcmp( pszDo, "recenter" ) )
		gEngfuncs.pfnClientCmd( "rc_vr_recenter\n" );
	else if ( !strcmp( pszDo, "options" ) )
	{
		if ( s_bRcRmlVrGame )
			RcRml_VrClose( false );
		gEngfuncs.pfnServerCmd( "optionshack 2" );
	}
	else if ( !strcmp( pszDo, "quit" ) )
		gEngfuncs.pfnClientCmd( "quit\n" );
	else if ( s_bRcRmlVrGame )
	{
		const bool bLoad = !strcmp( pszDo, "load" ), bMenu = !strcmp( pszDo, "mainmenu" );
		RcRml_VrClose( true );
		if ( bLoad )
			gEngfuncs.pfnClientCmd( "map c_loadgame\n" );	// as the game menu's Load game
		else if ( bMenu )
			gEngfuncs.pfnClientCmd( "to3dmenu\n" );
	}
	else
	{
		// the picture menu's own entries (CGameMenu::ActionSignal); each comes back to it, and it to this page
		static const struct { const char *name; int cmd; } rgCmd[] =
			{ { "newgame", 1 }, { "load", 2 }, { "campaigns", 3 }, { "language", 6 }, { "unlockables", 7 }, { "extras", 8 } };
		CGameMenu *pMenu = gViewPort ? gViewPort->m_pGameMenu_guess : NULL;
		if ( !pMenu )
			return;
		// these two screens go over the picture menu, which RcRml_VrFrame brings back under them
		if ( !strcmp( pszDo, "coop" ) )
			RcCoopMenu_Open();
		else if ( !strcmp( pszDo, "achievements" ) )
			RcAchMenu_Open();
		for ( const auto &c : rgCmd )
		{
			if ( strcmp( pszDo, c.name ) )
				continue;
			RcRml_VrClose( false );
			pMenu->ActionSignal( c.cmd );
			break;
		}
	}
}

// HUD_Frame
static void RcRml_VrFrame( void )
{
	RcVrMenu_Frame();
	if ( s_szRcRmlVrDo[0] )
	{
		char szDo[sizeof( s_szRcRmlVrDo )];
		strcpy( szDo, s_szRcRmlVrDo );
		s_szRcRmlVrDo[0] = 0;
		if ( s_bRcRmlVr )
			RcRml_VrDo( szDo );
	}

	CGameMenu *pMenu = gViewPort ? gViewPort->m_pGameMenu_guess : NULL;
	const char *pszLevel = gEngfuncs.pfnGetLevelName();
	const bool bMenuMap = pszLevel && strstr( pszLevel, "game_menu" );
	if ( s_bRcRmlVr && s_bRcRmlVrGame == bMenuMap )
		RcRml_VrClose( false );		// another map came under it
	if ( s_bRcRmlVr && !s_bRcRmlVrGame )
		RcCoopMenu_Solve();			// B406: a Steam lobby joined on the menu opens its screen
	const bool bOver = RcCoopMenu_Visible() || RcAchMenu_Visible();
	if ( s_bRcRmlVr && !s_bRcRmlVrGame && bOver && pMenu )
	{
		RcRml_VrClose( false );		// this page would be over them
		pMenu->setVisible( true );
		gViewPort->UpdateCursorState();
	}

	// the picture menu shows: this page takes its place, a few frames later, as the lobby and the campaign asked for at
	// the start open from the picture menu's first frame
	static int s_iShown;
	static bool s_bFailed;
	if ( !pMenu || !pMenu->isVisible() || !bMenuMap || !RcVrMenu_On() || !gEngfuncs.GetLocalPlayer() )
	{
		s_iShown = 0;
		return;
	}
	if ( s_bFailed || bOver || s_pRcRmlDoc || s_pRcRmlCampDoc || s_szRcRmlPending[0] || ++s_iShown < 4 )
		return;
	s_iShown = 0;
	pMenu->setVisible( false );
	if ( !RcRml_VrOpen( false ) )
	{
		s_bFailed = true;		// no page: the picture menu, with the laser
		pMenu->setVisible( true );
	}
	gViewPort->UpdateCursorState();
}

// HUD_Frame
static int s_iRcRmlFrames, s_iRcRmlStateFrame = -1;	// B621: pictures drawn, and the one Begin last read GL's state in

// B621: HUD_Redraw, once for each picture (smooth frames draw more than one a game frame), before VGUI paints
void RcRml_Picture( void )
{
	s_iRcRmlFrames++;
}

void RcRml_Frame( void )
{
	if ( s_szRcRmlBrowserDo[0] )	// B615: the browser's play, load or back, out of RmlUi's event handling
	{
		char szDo[sizeof( s_szRcRmlBrowserDo )];
		strcpy( szDo, s_szRcRmlBrowserDo );
		s_szRcRmlBrowserDo[0] = 0;
		RcRml_BrowserEvent( szDo, 0 );
	}

	if ( RcVR_Active() )
		RcRml_VrFrame();	// B633

	if ( !s_szRcRmlPending[0] || !gViewPort || !gViewPort->m_pGameMenu_guess || !gViewPort->m_pGameMenu_guess->isVisible() ||
		!gEngfuncs.GetLocalPlayer() )
		return;
	char szFolder[RC_CAMPAIGN_FOLDER];
	strcpy( szFolder, s_szRcRmlPending );
	s_szRcRmlPending[0] = 0;

	RcRmlCampaign_t c = {};
	RcRml_ReadManifest( szFolder, c );
	if ( !c.szFirstMap[0] )
	{
		gEngfuncs.Con_Printf( "rc_campaign_menu: custom/%s has no maps/*.custom with a first map\n", szFolder );
		return;
	}
	RcCampaign_MakeKey( szFolder, c.szKey );
	gViewPort->m_pGameMenu_guess->setVisible( false );
	if ( !RcRml_CampaignMenu( szFolder, c.szKey, c.szFirstMap, c.szTitle, c.szAuthor ) )
	{
		// no menu of its own: the difficulty screen for it, as the Custom Campaign list does
		s_RcRmlCamp = c;
		_snprintf( s_RcRmlCamp.szFolder, sizeof( s_RcRmlCamp.szFolder ) - 1, "%s", szFolder );
		RcRml_CampaignDifficulty();
	}
	gViewPort->UpdateCursorState();
}


//-----------------------------------------------------------------------------
// B606: the campaign scripts' pages (hl.dll rc_script_api.cpp, Player.OpenPage and the rest, docs/scripting.md
// "Pages"). The server sends RcPage messages to this player: open a page of the running campaign's resource/rml
// folder, close one or all, and change an element by its id (its text, its RML, a class, an attribute). A page with the
// cursor takes the mouse and the keyboard (Escape closes it and tells the script "closed"); one without only shows over
// the game. A page's event attributes are actions, never console commands:
//   send <name> [value]	OnPage(player, name, value) in the scripts; without a value, the event's or the element's value
//   close				closes this page (the scripts hear "closed")
//   sound <file>		plays sound/<file>
// Every page closes when a map starts (InitHUD): the scripts open them again in OnMapStart and OnMapRestore.
//-----------------------------------------------------------------------------
enum { RC_PAGE_OPEN = 1, RC_PAGE_CLOSE, RC_PAGE_TEXT, RC_PAGE_RML, RC_PAGE_CLASS, RC_PAGE_ATTR, RC_PAGE_PART };
static Rml::String s_RcRmlPart;	// a long text that comes in parts before its message

static bool RcRml_IsScriptDoc( Rml::ElementDocument *doc )
{
	if ( !doc )
		return false;
	for ( const RcRmlScriptPage &page : s_RcRmlPages )
	{
		if ( page.doc == doc )
			return true;
	}
	return false;
}

// tells the scripts (rc_page name value: quotes and line ends cannot be in it)
static void RcRml_PageSend( const Rml::String &name, Rml::String value )
{
	for ( char &c : value )
	{
		if ( c == '"' || (unsigned char)c < ' ' )
			c = ' ';
	}
	if ( value.size() > 255 )
		value.resize( 255 );
	char szCmd[320];
	_snprintf( szCmd, sizeof( szCmd ) - 1, "rc_page \"%s\" \"%s\"", name.c_str(), value.c_str() );
	szCmd[sizeof( szCmd ) - 1] = 0;
	gEngfuncs.pfnServerCmd( szCmd );
}

static void RcRml_PageClose( size_t i, bool bTell )
{
	if ( i >= s_RcRmlPages.size() )
		return;
	RcRmlScriptPage page = s_RcRmlPages[i];
	s_RcRmlPages.erase( s_RcRmlPages.begin() + i );
	if ( page.doc )
		page.doc->Close();
	if ( bTell )
		RcRml_PageSend( "closed", page.name );
	RcRml_Show( false );
}

// InitHUD: a map starts
void RcRml_ClosePages( void )
{
	while ( !s_RcRmlPages.empty() )
		RcRml_PageClose( s_RcRmlPages.size() - 1, false );
	s_RcRmlPart.clear();
}

static void RcRml_PageAction( const Rml::String &line, Rml::Event &event )
{
	char szVerb[32] = "", szName[64] = "", szValue[256] = "";
	sscanf( line.c_str(), "%31s %63s %255[^\n]", szVerb, szName, szValue );
	Rml::Element *el = event.GetCurrentElement();
	Rml::ElementDocument *doc = el ? el->GetOwnerDocument() : NULL;

	if ( !strcmp( szVerb, "send" ) && szName[0] )
	{
		Rml::String value = szValue;
		if ( value.empty() )
			value = event.GetParameter<Rml::String>( "value", "" );
		if ( value.empty() && el )
			value = el->GetAttribute<Rml::String>( "value", "" );
		RcRml_PageSend( szName, value );
	}
	else if ( !strcmp( szVerb, "close" ) )
	{
		for ( size_t i = 0; i < s_RcRmlPages.size(); i++ )
		{
			if ( s_RcRmlPages[i].doc == doc )
			{
				RcRml_PageClose( i, true );
				break;
			}
		}
	}
	else if ( !strcmp( szVerb, "sound" ) && RcRml_PlainName( szName ) )
		IrrKlangPlaySFX_guess( szName, 0, false, Vector( 0, 0, 0 ) );
	else
		gEngfuncs.Con_Printf( "Script page: \"%s\" is not an action a page can run (send, close, sound)\n", line.c_str() );
}

Rml::Element *RcCampHud_Element( const Rml::String &id );	// rc_camphud.cpp

static Rml::Element *RcRml_PageElement( const Rml::String &id )
{
	for ( size_t i = s_RcRmlPages.size(); i-- > 0; )	// the last page opened first
	{
		if ( Rml::Element *e = s_RcRmlPages[i].doc ? s_RcRmlPages[i].doc->GetElementById( id ) : NULL )
			return e;
	}
	return RcCampHud_Element( id );	// B623: then the campaign's HUD page
}

static Rml::String RcRml_Escape( const Rml::String &text )
{
	Rml::String out;
	for ( char c : text )
	{
		if ( c == '&' )
			out += "&amp;";
		else if ( c == '<' )
			out += "&lt;";
		else if ( c == '>' )
			out += "&gt;";
		else
			out += c;
	}
	return out;
}

static int __MsgFunc_RcPage( const char *pszName, int iSize, void *pbuf )
{
	BEGIN_READ( pbuf, iSize );
	const int op = READ_BYTE();
	if ( op == RC_PAGE_PART )
	{
		if ( s_RcRmlPart.size() < 8192 )
			s_RcRmlPart += READ_STRING();
		return 1;
	}
	Rml::String a = READ_STRING();
	Rml::String b = READ_STRING();
	Rml::String text = s_RcRmlPart + READ_STRING();
	s_RcRmlPart.clear();
	const int flag = READ_BYTE();
	if ( !RcRml_Start() )
		return 1;

	if ( op == RC_PAGE_OPEN )
	{
		const char *pszFolder = gEngfuncs.pfnGetCvarString( "rc_campaign" );
		if ( !pszFolder || !pszFolder[0] || !RcRml_PlainName( a.c_str() ) )
			return 1;
		for ( size_t i = 0; i < s_RcRmlPages.size(); i++ )
		{
			if ( s_RcRmlPages[i].name == a )
			{
				RcRml_PageClose( i, false );	// opened again: from its file again
				break;
			}
		}
		RcRml_Fit();
		Rml::String path = Rml::String( "custom/" ) + pszFolder + "/resource/rml/" + a;
		Rml::ElementDocument *doc = s_pRcRmlContext->LoadDocument( path );
		if ( !doc )
		{
			gEngfuncs.Con_Printf( "Script page: could not open %s\n", path.c_str() );
			return 1;
		}
		s_RcRmlPages.push_back( { a, doc, flag != 0 } );
		doc->Show( Rml::ModalFlag::None, flag ? Rml::FocusFlag::Document : Rml::FocusFlag::None );
		RcRml_Show( true );
	}
	else if ( op == RC_PAGE_CLOSE )
	{
		for ( size_t i = s_RcRmlPages.size(); i-- > 0; )
		{
			if ( a.empty() || s_RcRmlPages[i].name == a )
				RcRml_PageClose( i, false );
		}
	}
	else if ( Rml::Element *e = RcRml_PageElement( a ) )
	{
		if ( op == RC_PAGE_TEXT )
			e->SetInnerRML( RcRml_Escape( text ) );
		else if ( op == RC_PAGE_RML )
			e->SetInnerRML( text );
		else if ( op == RC_PAGE_CLASS )
			e->SetClass( b, flag != 0 );
		else if ( op == RC_PAGE_ATTR )
			e->SetAttribute( b, text );
	}
	return 1;
}

//-----------------------------------------------------------------------------
// HUD_Key_Event: the keyboard goes to the open page; true takes the key from the game
//-----------------------------------------------------------------------------
static Rml::Input::KeyIdentifier RcRmlKey( int key )
{
	using namespace Rml::Input;
	if ( key >= 'a' && key <= 'z' )
		return (KeyIdentifier)( KI_A + key - 'a' );
	if ( key >= '0' && key <= '9' )
		return (KeyIdentifier)( KI_0 + key - '0' );
	switch ( key )
	{
	case K_TAB:			return KI_TAB;
	case K_ENTER:		return KI_RETURN;
	case K_SPACE:		return KI_SPACE;
	case K_BACKSPACE:	return KI_BACK;
	case K_UPARROW:		return KI_UP;
	case K_DOWNARROW:	return KI_DOWN;
	case K_LEFTARROW:	return KI_LEFT;
	case K_RIGHTARROW:	return KI_RIGHT;
	case K_INS:			return KI_INSERT;
	case K_DEL:			return KI_DELETE;
	case K_PGDN:		return KI_NEXT;
	case K_PGUP:		return KI_PRIOR;
	case K_HOME:		return KI_HOME;
	case K_END:			return KI_END;
	case K_F8:			return KI_F8;
	}
	return KI_UNKNOWN;
}

bool RcRml_Key( int down, int key )
{
	if ( !RcRml_Visible() || !s_pRcRmlContext )
		return false;
	if ( key == K_MWHEELDOWN || key == K_MWHEELUP )
	{
		// B616: the engine turns the wheel into these keys (sys_sdlwind.cpp); VGUI1 never handed it to the panel, so
		// no page could be scrolled with the wheel
		if ( down )
			s_pRcRmlContext->ProcessMouseWheel( key == K_MWHEELDOWN ? 1.0f : -1.0f, RcRmlMods() );
		return true;
	}
	if ( key >= K_MOUSE1 && key <= K_MOUSE5 )
		return true;	// VGUI1 hands the mouse to the panel (CRcRmlInput)
	if ( key == '`' || key == '~' )
		return false;	// the console
	if ( key == K_ESCAPE )
	{
		if ( down && s_pRcRmlDoc )
			RcRmlClose_f();
		else if ( down && s_pRcRmlCampDoc )
			RcRml_CampaignClose( true );	// B605: back to ReCoF's menu
		else if ( down )
		{
			for ( size_t i = s_RcRmlPages.size(); i-- > 0; )	// B606: the last page that takes the mouse
			{
				if ( s_RcRmlPages[i].cursor )
				{
					RcRml_PageClose( i, true );
					break;
				}
			}
		}
		return true;
	}

	const int mods = RcRmlMods();
	const Rml::Input::KeyIdentifier ki = RcRmlKey( key );
	if ( !down )
	{
		if ( ki != Rml::Input::KI_UNKNOWN )
			s_pRcRmlContext->ProcessKeyUp( ki, mods );
		return true;
	}
	if ( ki != Rml::Input::KI_UNKNOWN )
		s_pRcRmlContext->ProcessKeyDown( ki, mods );
	if ( key >= 32 && key < 127 && !( mods & ( Rml::Input::KM_CTRL | Rml::Input::KM_ALT ) ) )
	{
		// the engine sends the unshifted character: the shifted one from the keyboard layout
		BYTE state[256];
		WCHAR wc[4];
		GetKeyboardState( state );
		const UINT vk = VkKeyScanA( (CHAR)key ) & 0xFF;
		if ( ToUnicode( vk, MapVirtualKeyA( vk, MAPVK_VK_TO_VSC ), state, wc, 4, 0 ) == 1 && wc[0] >= 32 )
			s_pRcRmlContext->ProcessTextInput( (Rml::Character)wc[0] );
	}
	return true;
}

void RcRml_Init( void )
{
	gEngfuncs.pfnAddCommand( "rml_open", RcRmlOpen_f );
	gEngfuncs.pfnAddCommand( "rml_demo", RcRmlDemo_f );
	gEngfuncs.pfnAddCommand( "rml_close", RcRmlClose_f );
	gEngfuncs.pfnAddCommand( "rc_gameui_up", RcRmlGameUIUp_f );	// B618
	gEngfuncs.pfnAddCommand( "rml_reload", RcRmlReload_f );
	gEngfuncs.pfnAddCommand( "rml_debug", RcRmlDebug_f );
	gEngfuncs.pfnAddCommand( "rc_campaign_menu", RcRmlCampaignMenu_f );	// B605
	gEngfuncs.pfnHookUserMsg( "RcPage", __MsgFunc_RcPage );	// B606
}

// IN_Shutdown, before the engine unloads client.dll; the GL context is still there
void RcRml_Shutdown( void )
{
	if ( !s_bRcRmlUp )
		return;
	void RcHudText_Shutdown( void );
	RcHudText_Shutdown();	// B620: the HUD labels' contexts
	void RcCampHud_Shutdown( void );
	RcCampHud_Shutdown();	// B623: a campaign's HUD page
	s_pRcRmlDoc = NULL;
	s_pRcRmlCampDoc = NULL;
	s_RcRmlPages.clear();
	s_RcRmlCvarModel = Rml::DataModelHandle();
	s_RcRmlCampModel = Rml::DataModelHandle();
	s_RcRmlVrModel = Rml::DataModelHandle();
	if ( s_pRcRmlContext )
		Rml::Debugger::Shutdown();
	Rml::Shutdown();
	s_pRcRmlContext = NULL;
	s_bRcRmlUp = false;
}

//-----------------------------------------------------------------------------
// B620: for the HUD's text (rc_hudtext.cpp): RmlUi started (false when it cannot be), a context laid out and drawn
// now, inside a VGUI panel's paint, and a text of the game's (Latin-1) as RML
//-----------------------------------------------------------------------------
bool RcRml_Ready( void )
{
	return RcRml_Start();
}

void RcRml_RenderContext( Rml::Context *ctx )
{
	ctx->Update();
	s_RcRmlRender.KeepState( s_iRcRmlStateFrame == s_iRcRmlFrames );	// B621: GL's state read once a frame
	s_iRcRmlStateFrame = s_iRcRmlFrames;
	s_RcRmlRender.Begin( ScreenWidth, ScreenHeight );
	ctx->Render();
	s_RcRmlRender.End();
	s_RcRmlRender.KeepState( false );
}

Rml::String RcRml_TextRml( const char *pszLatin1 )
{
	return RcRml_Escape( RcRml_Latin1( pszLatin1 ) );
}
