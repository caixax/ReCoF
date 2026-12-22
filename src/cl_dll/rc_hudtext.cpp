//-----------------------------------------------------------------------------
// ReCoF (B620): smooth HUD text. Cry of Fear's HUD labels draw bitmap fonts (gfx/vgui/fonts/<width>_<scheme>.tga:
// Arial without antialiasing, one size for each screen width up to the 1600 set), which HUD size (rc_hud_scale, B560)
// stretches. With rc_hud_font 1 a CRcTextLabel draws the same text with RmlUi from Liberation Sans (SIL OFL 1.1, made
// with Arial's metrics, so a line keeps its width), antialiased, at the size it shows on the screen: the bitmap
// font's size, and sharp when HUD size grows it. Each label draws in its own turn in VGUI's order (the hint text over
// the hint bar), from a small RmlUi context of its own made the first time it shows text; its colour and fades are the
// label's own (VGUI's alpha, 0 opaque), and so are its place and content alignment.
//-----------------------------------------------------------------------------

// RmlUi first: the game's headers define macros (min, max and Windows' A and W names) its headers would trip on
#include <RmlUi/Core.h>

#include "hud.h"
#include "cl_util.h"
#include "vgui_TeamFortressViewport.h"
#include "rc_hudtext.h"
#include "rc_client.h"

#include <stdio.h>
#include <stdarg.h>
#include <string.h>

// rc_rml.cpp
bool RcRml_Ready( void );
void RcRml_RenderContext( Rml::Context *ctx );
Rml::String RcRml_TextRml( const char *pszLatin1 );

static cvar_t		*rc_hud_font;
static CRcTextLabel	*s_pRcTextLabels;	// every label
static int			s_iRcTextContexts;	// for the contexts' names

void RcHudText_Init( void )
{
	rc_hud_font = gEngfuncs.pfnRegisterVariable( "rc_hud_font", "1", FCVAR_ARCHIVE );
}

void RcHudText_Shutdown( void )
{
	for ( CRcTextLabel *p = s_pRcTextLabels; p; p = p->m_pNext )
		p->ReleaseSmooth();
}

CRcTextLabel::CRcTextLabel( const char *text, int x, int y, int wide, int tall ) : vgui::Label( text, x, y, wide, tall )
{
	m_pFont = NULL;
	m_iFace = -1;
	m_pCtx = m_pBox = m_pTextEl = NULL;
	m_szStyle[0] = m_szColor[0] = 0;
	strncpy( m_szText, text ? text : "", sizeof( m_szText ) - 1 );
	m_szText[sizeof( m_szText ) - 1] = 0;
	m_bTextDirty = true;
	m_pNext = s_pRcTextLabels;
	s_pRcTextLabels = this;
}

CRcTextLabel::~CRcTextLabel()
{
	ReleaseSmooth();
	for ( CRcTextLabel **pp = &s_pRcTextLabels; *pp; pp = &( *pp )->m_pNext )
	{
		if ( *pp == this )
		{
			*pp = m_pNext;
			break;
		}
	}
}

void CRcTextLabel::ReleaseSmooth( void )
{
	if ( m_pCtx )
		Rml::RemoveContext( ( (Rml::Context *)m_pCtx )->GetName() );
	m_pCtx = m_pBox = m_pTextEl = NULL;
	m_szStyle[0] = m_szColor[0] = 0;
	m_bTextDirty = true;
}

void CRcTextLabel::setText( int textBufferLen, const char *text )
{
	if ( !text )
		text = "";
	if ( strncmp( m_szText, text, sizeof( m_szText ) - 1 ) )
	{
		strncpy( m_szText, text, sizeof( m_szText ) - 1 );
		m_szText[sizeof( m_szText ) - 1] = 0;
		m_bTextDirty = true;
	}
	vgui::Label::setText( textBufferLen, text );
}

void CRcTextLabel::setFont( vgui::Font *font )
{
	if ( font != m_pFont )
	{
		m_pFont = font;
		m_iFace = -2;
		m_szStyle[0] = 0;
		m_bTextDirty = true;
	}
	vgui::Label::setFont( font );
}

// Label's printf-style setText, which formats into 4096 bytes as vgui.dll does
void CRcTextLabel::setText( const char *format, ... )
{
	char buf[4096];
	va_list args;
	va_start( args, format );
	_vsnprintf( buf, sizeof( buf ) - 1, format ? format : "", args );
	va_end( args );
	buf[sizeof( buf ) - 1] = 0;
	setText( (int)strlen( buf ) + 1, buf );
}

void CRcTextLabel::paint()
{
	if ( !PaintSmooth() )
		vgui::Label::paint();
}

// the Arial schemes: the bitmap font's size in whole pixels from 640, 800 and 1024 wide (the sizes whose letter widths
// best match the .chw files beside the fonts; font info.txt there names Arial 10, 12, 14 points for "credits", Arial
// Bold 26, 28, 30 for "chaptertitle" and 20, 22, 24 for "creditstitle"), bold or not, and what a space is: the bitmap
// fonts' letters have Arial's widths, but the bold faces' space is twice Arial's (23 pixels in the 30 point
// "chaptertitle", where Arial has 11.1), so there it is an en and a hair space (0.58 of the size), and a line keeps its
// length (the chapter title's underline, drawn from the bitmap font's width, fits it); the regular faces need less
// (credits: a space of 5, 7 and 7 pixels against Arial's 3.6, 4.4 and 5.3: a space and a hair space at 13 and 16
// pixels, and at 19 pixels, its 18.7 rounded up, the letters make up the difference; measured at 800 and 1280 wide).
// B627: "pager" (chat, the names and health of the others, what the player looks at, votes, the co-op statistics) is
// Arial 8 points drawn without smoothing in the bitmap files: its .chw widths are Liberation Sans at 9, 10 and 11
// pixels (0.3 of a pixel a letter off), with a space of 4, 5 and 5 pixels against 2.5, 2.8 and 3.1, so a space and
// two hair spaces, a space, and a space and a hair space keep a line of chat within 3 percent of its length
#define RC_SPACE		" "
#define RC_SPACE_HAIR	" \xE2\x80\x8A"
#define RC_SPACE_WIDE	"\xE2\x80\x82\xE2\x80\x8A"	// an en and a hair space
#define RC_SPACE_HAIR2	" \xE2\x80\x8A\xE2\x80\x8A"	// a space and two hair spaces

struct RcHudFace_t
{
	const char	*scheme;
	float		px[3];
	bool		bold;
	const char	*space[3];
};

static const RcHudFace_t s_RcHudFaces[] =
{
	{ "credits",		{ 13, 16, 19 },	false,	{ RC_SPACE_HAIR, RC_SPACE_HAIR, RC_SPACE } },
	{ "chaptertitle",	{ 35, 37, 40 },	true,	{ RC_SPACE_WIDE, RC_SPACE_WIDE, RC_SPACE_WIDE } },
	{ "creditstitle",	{ 27, 29, 32 },	true,	{ RC_SPACE_WIDE, RC_SPACE_WIDE, RC_SPACE_WIDE } },
	{ "inventory",		{ 13, 13, 13 },	false,	{ RC_SPACE_HAIR, RC_SPACE_HAIR, RC_SPACE_HAIR } },
	{ "pager",			{ 9, 10, 11 },	false,	{ RC_SPACE_HAIR2, RC_SPACE, RC_SPACE_HAIR } },
};

// the scheme of a font, or -1
static int RcHudText_Face( vgui::Font *font )
{
	if ( !font || !gViewPort )
		return -1;
	CSchemeManager *schemes = gViewPort->GetSchemeManager();
	for ( int i = 0; i < (int)( sizeof( s_RcHudFaces ) / sizeof( s_RcHudFaces[0] ) ); i++ )
	{
		if ( schemes->getFont( schemes->getSchemeHandle( s_RcHudFaces[i].scheme ) ) == font )
			return i;
	}
	return -1;
}

// which of the bitmap font sets the screen's width takes: 640, 800, or 1024 and more
static int RcHudText_Set( void )
{
	return ScreenWidth >= 1024 ? 2 : ScreenWidth >= 800 ? 1 : 0;
}

// HUD size multiplies the size, so a line keeps its proportions at every size
static float RcHudText_Px( int iFace )
{
	return s_RcHudFaces[iFace].px[RcHudText_Set()];
}

static const char s_szRcTextDoc[] =
	"<rml><head><style>"
	"body { width: 100%; height: 100%; }"
	"#box { position: absolute; display: flex; flex-direction: row; }"
	"#t { white-space: pre; font-family: \"Liberation Sans\"; }"
	"</style></head><body><div id=\"box\"><div id=\"t\"></div></div></body></rml>";

bool CRcTextLabel::PaintSmooth( void )
{
	if ( !rc_hud_font || !rc_hud_font->value || !gViewPort )
		return false;
	if ( m_iFace == -2 )
		m_iFace = RcHudText_Face( m_pFont );
	if ( m_iFace < 0 || !RcRml_Ready() )
		return false;

	int r, g, b, a;
	getFgColor( r, g, b, a );
	const char *p = m_szText;
	while ( *p == ' ' || *p == '\n' || *p == '\r' )
		p++;
	if ( a >= 255 || !*p )
		return true;	// nothing to see

	if ( !m_pCtx )
	{
		char name[32];
		sprintf( name, "rchudtext%d", ++s_iRcTextContexts );
		Rml::Context *ctx = Rml::CreateContext( name, Rml::Vector2i( ScreenWidth, ScreenHeight ) );
		if ( !ctx )
			return false;
		Rml::ElementDocument *doc = ctx->LoadDocumentFromMemory( s_szRcTextDoc );
		if ( !doc )
		{
			Rml::RemoveContext( name );
			return false;
		}
		doc->Show();
		m_pCtx = ctx;
		m_pBox = doc->GetElementById( "box" );
		m_pTextEl = doc->GetElementById( "t" );
		m_bTextDirty = true;
	}

	Rml::Context *ctx = (Rml::Context *)m_pCtx;
	Rml::Element *box = (Rml::Element *)m_pBox, *text = (Rml::Element *)m_pTextEl;
	if ( ctx->GetDimensions() != Rml::Vector2i( ScreenWidth, ScreenHeight ) )
		ctx->SetDimensions( Rml::Vector2i( ScreenWidth, ScreenHeight ) );

	// where VGUI draws the label, in the viewport's pixels, grown about its anchor as HUD size grows it
	int x0, y0, x1, y1, vx0, vy0, vx1, vy1;
	getAbsExtents( x0, y0, x1, y1 );
	gViewPort->getAbsExtents( vx0, vy0, vx1, vy1 );
	float fx0 = (float)( x0 - vx0 ), fy0 = (float)( y0 - vy0 ), fx1 = (float)( x1 - vx0 ), fy1 = (float)( y1 - vy0 );
	float s, ax, ay;
	if ( RcHudPanelScale( this, s, ax, ay ) )
	{
		fx0 = ax + ( fx0 - ax ) * s;
		fx1 = ax + ( fx1 - ax ) * s;
		fy0 = ay + ( fy0 - ay ) * s;
		fy1 = ay + ( fy1 - ay ) * s;
	}
	else
		s = 1;

	// the content alignment: west, middle or east across, north, middle or south down
	static const char *const across[3] = { "flex-start", "center", "flex-end" };
	static const char *const sides[3] = { "left", "center", "right" };
	int align = (int)_contentAlignment;
	if ( align < 0 || align > 8 )
		align = 4;

	float px = (float)(int)( RcHudText_Px( m_iFace ) * s + 0.5f );
	char style[256];
	sprintf( style, "left: %.1fpx; top: %.1fpx; width: %.1fpx; height: %.1fpx; justify-content: %s; align-items: %s; "
		"text-align: %s; font-size: %.0fpx; font-weight: %s;", fx0, fy0, fx1 - fx0, fy1 - fy0, across[align % 3],
		across[align / 3], sides[align % 3], px, s_RcHudFaces[m_iFace].bold ? "bold" : "normal" );
	if ( strcmp( style, m_szStyle ) )
	{
		strcpy( m_szStyle, style );
		box->SetAttribute( "style", Rml::String( style ) );
	}

	char color[48];
	sprintf( color, "rgba(%d,%d,%d,%d)", r, g, b, 255 - a );
	if ( strcmp( color, m_szColor ) )
	{
		strcpy( m_szColor, color );
		text->SetProperty( "color", color );
	}

	if ( m_bTextDirty )
	{
		m_bTextDirty = false;
		Rml::String rml = RcRml_TextRml( m_szText ), wide;
		for ( char c : rml )
		{
			if ( c == ' ' )
				wide += s_RcHudFaces[m_iFace].space[RcHudText_Set()];
			else
				wide += c;
		}
		text->SetInnerRML( wide );
	}

	RcRml_RenderContext( ctx );
	return true;
}
