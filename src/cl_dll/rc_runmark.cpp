//-----------------------------------------------------------------------------
// ReCoF (B624): the scoreboard's statistics on screen: the grain of loading screens, the run timer's rounding mark
// (rc_speedrun.cpp) and the serial at the end of a timed run, all from what the server sends (hl.dll rc_runstat.cpp)
//-----------------------------------------------------------------------------

#include "hud.h"
#include "cl_util.h"
#include "parsemsg.h"
#include "vgui_TeamFortressViewport.h"
#include "rc_hudtext.h"
#include "rc_client.h"
#include "Credits_guess.h"

#include <string.h>
#include <ctype.h>

static unsigned int	s_uRcGrain;
static bool			s_bRcGrainTone;
static bool			s_bRcGrain;
static bool			s_bRcMark;
static char			s_szRcMarkMap[64];
static char			s_szRcMarkLevel[64];
static char			s_szRcSerial[32];
static bool			s_bRcStatsAsked;	// the statistics screen showing asked for its serial

// the variant of the grain for one place: the map a loading screen leads to, or a minute of the run
static int RcMark_Variant( const char *pszWhat )
{
	unsigned int h = 2166136261u;
	for ( int i = 0; i < 4; i++ )
	{
		h ^= ( s_uRcGrain >> ( i * 8 ) ) & 0xFF;
		h *= 16777619u;
	}
	for ( const char *p = pszWhat; *p; p++ )
	{
		h ^= (unsigned char)tolower( (unsigned char)*p );
		h *= 16777619u;
	}
	int v = ( h >> 7 ) & 3;
	if ( s_bRcGrainTone )
		v = ( v + 1 + ( ( h >> 13 ) % 3 ) ) & 3;
	return v;
}

int RcRunMark_TimerVariant( int iMinute )
{
	if ( !s_bRcGrain )
		return 0;
	char sz[16];
	sprintf( sz, "m%d", iMinute );
	return RcMark_Variant( sz );
}

static const char *RcMark_Level( void )
{
	const char *p = gEngfuncs.pfnGetLevelName();
	return p ? p : "";
}

//-----------------------------------------------------------------------------
// the grain: three specks in the bottom right corner of the loading screen, in one of four shapes
//-----------------------------------------------------------------------------
class CRcMarkPanel : public vgui::Panel
{
public:
	CRcMarkPanel() : vgui::Panel( 0, 0, 8, 8 ) { setPaintBackgroundEnabled( false ); }

	void Place( void )
	{
		int s = ScreenHeight / 160 > 4 ? ScreenHeight / 160 : 4;
		int margin = ScreenHeight / 20;
		setBounds( ScreenWidth - margin - 3 * s, ScreenHeight - margin - 3 * s, 3 * s, 3 * s );
	}

protected:
	void paintBackground() override {}
	void paint() override
	{
		if ( !s_bRcMark || strcmp( RcMark_Level(), s_szRcMarkLevel ) )
			return;
		int s = ScreenHeight / 160 > 4 ? ScreenHeight / 160 : 4;
		static const int shapes[4][6] =
		{
			{ 0, 2, 2, 2, 1, 0 },
			{ 0, 0, 2, 0, 1, 2 },
			{ 0, 0, 0, 2, 2, 1 },
			{ 2, 0, 2, 2, 0, 1 },
		};
		const int *sh = shapes[RcMark_Variant( s_szRcMarkMap )];
		drawSetColor( 210, 210, 210, 70 );
		for ( int i = 0; i < 3; i++ )
			drawFilledRect( sh[i * 2] * s, sh[i * 2 + 1] * s, sh[i * 2] * s + s, sh[i * 2 + 1] * s + s );
	}
};

static CRcMarkPanel	*s_pRcMarkPanel;
static CRcTextLabel	*s_pRcSerialLabel;
static vgui::Panel	*s_pRcMarkParent;

static void RcMark_Panels( void )
{
	if ( !gViewPort )
		return;
	if ( s_pRcMarkParent != gViewPort )
	{
		s_pRcMarkPanel = NULL;	// a new viewport took the old ones with it
		s_pRcSerialLabel = NULL;
		s_pRcMarkParent = gViewPort;
	}
	if ( !s_pRcMarkPanel )
	{
		s_pRcMarkPanel = new CRcMarkPanel();
		s_pRcMarkPanel->setParent( gViewPort );
		s_pRcMarkPanel->setVisible( false );
	}
	if ( !s_pRcSerialLabel )
	{
		CSchemeManager *pSchemes = gViewPort->GetSchemeManager();
		s_pRcSerialLabel = new CRcTextLabel( "", 0, 0, ScreenWidth / 2, 28 );
		s_pRcSerialLabel->setParent( gViewPort );
		s_pRcSerialLabel->setFont( pSchemes->getFont( pSchemes->getSchemeHandle( "credits" ) ) );
		s_pRcSerialLabel->setFgColor( 190, 190, 190, 70 );
		s_pRcSerialLabel->setBgColor( 0, 0, 0, 255 );
		s_pRcSerialLabel->setContentAlignment( vgui::Label::a_east );
		s_pRcSerialLabel->setVisible( false );
	}
}

// the end statistics' screen (the credits' second page, with its title) of a single player game
static bool RcMark_Stats( void )
{
	CCredits *c = gViewPort ? gViewPort->m_pCredits_guess : NULL;
	return c && c->isVisible() && c->m_pStatsTitleLabel_guess && c->m_pStatsTitleLabel_guess->isVisible();
}

static void RcMark_Show( void )
{
	RcMark_Panels();
	if ( s_pRcMarkPanel )
	{
		s_pRcMarkPanel->Place();
		s_pRcMarkPanel->setVisible( s_bRcMark && !strcmp( RcMark_Level(), s_szRcMarkLevel ) );
	}
	if ( s_pRcSerialLabel )
	{
		int margin = ScreenHeight / 90 > 4 ? ScreenHeight / 90 : 4;
		s_pRcSerialLabel->setBounds( ScreenWidth / 2 - margin, ScreenHeight - margin - 28, ScreenWidth / 2, 28 );
		s_pRcSerialLabel->setText( (int)strlen( s_szRcSerial ) + 1, s_szRcSerial );
		s_pRcSerialLabel->setVisible( s_szRcSerial[0] && RcMark_Stats() );
	}
}

void RcRunMark_ClearSerial( void )
{
	s_szRcSerial[0] = 0;
	if ( s_pRcSerialLabel )
		s_pRcSerialLabel->setVisible( false );
}

// HUD_Redraw: the grain goes once the next map is in; the statistics screen asks for its serial when it shows, with
// the run timer's time, or the game's own time without a timed run, and shows it as long as it stays
void RcRunMark_Frame( void )
{
	if ( s_bRcMark && strcmp( RcMark_Level(), s_szRcMarkLevel ) )
		s_bRcMark = false;

	bool bStats = RcMark_Stats();
	if ( bStats && !s_bRcStatsAsked )
	{
		s_bRcStatsAsked = true;
		s_szRcSerial[0] = 0;
		int ms = RcRun_TimeMs();
		CCredits *c = gViewPort->m_pCredits_guess;
		if ( ms < 0 )
			ms = ( c->m_iHours_guess * 3600 + c->m_iMinutes_guess * 60 + c->m_iSeconds_guess ) * 1000;
		char szCmd[48];
		sprintf( szCmd, "rc_statsync e %d", ms );
		gEngfuncs.pfnServerCmd( szCmd );
	}
	else if ( !bStats )
		s_bRcStatsAsked = false;

	bool bLabel = s_szRcSerial[0] && bStats;
	if ( ( s_pRcMarkPanel && s_pRcMarkPanel->isVisible() != s_bRcMark ) || ( s_pRcSerialLabel && s_pRcSerialLabel->isVisible() != bLabel ) ||
		( bLabel && !s_pRcSerialLabel ) || ( s_pRcMarkParent && s_pRcMarkParent != gViewPort && bLabel ) )
		RcMark_Show();
}

static int __MsgFunc_RcStatW( const char *pszName, int iSize, void *pbuf )
{
	BEGIN_READ( pbuf, iSize );
	s_uRcGrain = (unsigned int)READ_LONG();
	s_bRcGrainTone = READ_BYTE() != 0;
	s_bRcGrain = true;
	return 1;
}

// the next map's name, just before the engine draws its loading screen
static int __MsgFunc_RcStatL( const char *pszName, int iSize, void *pbuf )
{
	BEGIN_READ( pbuf, iSize );
	strncpy( s_szRcMarkMap, READ_STRING(), sizeof( s_szRcMarkMap ) - 1 );
	s_szRcMarkMap[sizeof( s_szRcMarkMap ) - 1] = 0;
	strncpy( s_szRcMarkLevel, RcMark_Level(), sizeof( s_szRcMarkLevel ) - 1 );
	s_szRcMarkLevel[sizeof( s_szRcMarkLevel ) - 1] = 0;
	s_bRcMark = s_bRcGrain;
	RcMark_Show();
	return 1;
}

static int __MsgFunc_RcStatN( const char *pszName, int iSize, void *pbuf )
{
	BEGIN_READ( pbuf, iSize );
	strncpy( s_szRcSerial, READ_STRING(), sizeof( s_szRcSerial ) - 1 );
	s_szRcSerial[sizeof( s_szRcSerial ) - 1] = 0;
	RcMark_Show();
	return 1;
}

void RcRunMark_Init( void )
{
	gEngfuncs.pfnHookUserMsg( "RcStatW", __MsgFunc_RcStatW );
	gEngfuncs.pfnHookUserMsg( "RcStatL", __MsgFunc_RcStatL );
	gEngfuncs.pfnHookUserMsg( "RcStatN", __MsgFunc_RcStatN );
}
