// ReCoF speedrun HUD and aids: RebuiltSimon's information panel, HUD numbers, jump speed, ducktap and autojump,
// and an in-game run timer
//
// Copyright (C) 2025-2026 cd_n0 (RebuiltSimon, https://github.com/cd-n0/RebuiltSimon)
// Copyright (C) 2026 caixax (ReCoF)
//
// This program is free software: you can redistribute it and/or modify it under the terms of the GNU General
// Public License as published by the Free Software Foundation, version 3 of the License. This program is
// distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details. You
// should have received a copy of it with this program (LICENSES/GPL-3.0.txt); if not, see
// <https://www.gnu.org/licenses/>.
//
// The information panel, the HUD numbers and the jump speed (B310, B311), +rc_ducktap and rc_autojump were
// written from RebuiltSimon's source (Features/Visual/info.c and hud.c, Features/Movement/ducktap.c and
// autojump.c, SDK/Helpers/SpriteUtils/sprite_utils.c) and follow it closely, with rc_ names. RebuiltSimon is under
// the GNU General Public License version 3, and so is this whole file, as cd_n0 asked. The run timer (B312)
// counts the time the LiveSplit script cryoffear.asl counts, from the same values: real time, without pauses,
// loads, menus and the cutscenes that take the control away. rc_timer_start, rc_timer_stop and rc_timer_reset
// work it by hand as BunnymodXT's bxt_timer_* do, and the ReCoF autosplitter for LiveSplit (B313) reads it
// through g_RcRunTimer, so LiveSplit's game time is the game's.

#include "hud.h"
#include "cl_util.h"
#include "cvardef.h"
#include "usercmd.h"
#include "const.h"
#include "pm_defs.h"
#include "con_nprint.h"
#include "rc_client.h"
#include "rc_version.h"
#include "glmanager.h"
#include "vgui_TeamFortressViewport.h"
#include "HUDControl_guess.h"

#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>
#include <windows.h>

extern "C" playermove_t *pmove;		// pm_shared.c: the move client prediction ran last

// the speedometer and the other HUD numbers (B311)
static cvar_t	*rc_speedometer;
static cvar_t	*rc_speedometer_jump;
static cvar_t	*rc_speedometer_3d;
static cvar_t	*rc_speedometer_pos;
static cvar_t	*rc_speedometer_jump_pos;
static cvar_t	*rc_speedometer_color;
static cvar_t	*rc_hud_health;
static cvar_t	*rc_hud_health_pos;
static cvar_t	*rc_hud_stamina;
static cvar_t	*rc_hud_stamina_pos;
static cvar_t	*rc_hud_centered;
static vec3_t	s_vecLastVelocity;	// the velocity of the frame before
static int		s_bDucktapReleased;	// +rc_ducktap released duck on the frame before
static int		s_iJumpSpeed;		// the speed at the last takeoff

// the information panel (B310)
static cvar_t	*rc_info;
static cvar_t	*rc_info_offset;
static cvar_t	*rc_info_color;
static cvar_t	*rc_info_background;
static cvar_t	*rc_info_background_color;
static cvar_t	*rc_info_stats;
static cvar_t	*rc_info_ttl;
static cvar_t	*rc_info_health;
static cvar_t	*rc_info_stamina;
static cvar_t	*rc_info_speed;
static con_nprint_t	s_RcInfo;		// the engine's notify line being written
static int		s_iRcInfoLines;		// lines the panel took on the last frame, for its background
static int		s_iRcInfoWidth;		// its widest line in pixels

// the run timer (B312)
static cvar_t	*rc_hud_timer;
static cvar_t	*rc_hud_timer_pos;
static cvar_t	*rc_hud_timer_color;
static bool		s_bRunActive;		// a run was started and not reset, as LiveSplit's timer
static bool		s_bRunEnded;		// the run reached an ending; its time stays
static bool		s_bRunHeld;			// rc_timer_stop: the time stays until rc_timer_start
static bool		s_bRunCounting;		// the last frame counted
static double	s_flRunTime;		// seconds counted
static LARGE_INTEGER	s_liRunLast;	// when the last frame ran, 0 before the first
static bool		s_bRunViewPaused;	// cl.paused on the last view (V_CalcRefdef)
static int		s_iRunViewHealth = 100;	// the engine's health of the player on the last view (clientdata)
static bool		s_bRunVidInit;		// a map started loading and has not been drawn yet
static bool		s_bRunSpawned;		// the map was drawn once since it loaded

// what the ReCoF autosplitter reads (B313), found in client.dll by its tag as g_RcAutosplit is. A block of its
// own, so the script addition in docs/speedrun.md, which looks for g_RcAutosplit with its version 1, still finds
// it. The time is a double at an 8 byte boundary, written in one store
struct RcRunTimer_t
{
	char	magic[16];		// "ReCoF_RUNTIMER", written at start-up (the whole tag is in no other place)
	int		version;		// 2
	int		state;			// 0 reset, 1 running, 2 stopped by rc_timer_stop, 3 ended at an ending
	double	time;			// seconds counted
	int		runId;			// one more each time a run starts from zero
	int		counting;		// the time advanced on the last frame
	char	recof[16];		// RECOF_VERSION
	// the game state the timer and the autosplitter's split rules use
	char	map[48];		// the map being played, as "c_nightmare.bsp"; empty out of a game
	int		loading;		// a map is loading or not drawn yet since it loaded
	int		paused;			// the game is paused (the engine's cl.paused)
	int		dead;			// the player has no health
	int		cutscene;		// the cutscene bars are on
	int		frozen;			// the player cannot move
	int		newmap;			// one more each time a map is drawn for the first time after it loaded
};

RcRunTimer_t g_RcRunTimer;

//-----------------------------------------------------------------------------
// helpers
//-----------------------------------------------------------------------------

// RebuiltSimon shows its HUD in a map, not in the 3D menu
static bool RcInGame( void )
{
	const char *pszLevel = gEngfuncs.pfnGetLevelName();

	return pszLevel && pszLevel[0] && strncmp( pszLevel, "maps/c_game_menu", 16 ) && gEngfuncs.GetLocalPlayer();
}

static float RcSpeed( const float *v )
{
	if ( rc_speedometer_3d->value )
		return sqrt( v[0] * v[0] + v[1] * v[1] + v[2] * v[2] );

	return sqrt( v[0] * v[0] + v[1] * v[1] );
}

// a normalized position "x y" (0 to 1 of the screen) in pixels; a value that does not parse keeps the default
static void RcParsePos( const cvar_t *cvar, float flDefX, float flDefY, int *x, int *y )
{
	float fx, fy;

	if ( sscanf( cvar->string, "%f %f", &fx, &fy ) != 2 )
	{
		fx = flDefX;
		fy = flDefY;
	}

	*x = (int)( fx * ScreenWidth );
	*y = (int)( fy * ScreenHeight );
}

// "r g b" or "r g b a", 0 to 255; a value that does not parse keeps what color holds
static void RcParseColor( const cvar_t *cvar, int *color, int count )
{
	int v[4];

	if ( sscanf( cvar->string, "%d %d %d %d", &v[0], &v[1], &v[2], &v[3] ) < count )
		return;

	for ( int i = 0; i < count; i++ )
		color[i] = v[i] < 0 ? 0 : ( v[i] > 255 ? 255 : v[i] );
}

static int RcStamina( void )
{
	return ( gViewPort && gViewPort->m_pHUDControl_guess ) ? gViewPort->m_pHUDControl_guess->m_iStamina_guess : 0;
}

// a rectangle blended over the picture; FillRGBA adds its color and cannot darken
static void RcFillBlend( int x, int y, int w, int h, const int *rgba )
{
	if ( !gl.IsGLAllowed() )
		return;

	GLboolean bAlphaTest = gl.glIsEnabled( GL_ALPHA_TEST );

	gl.glDisable( GL_TEXTURE_2D );
	gl.glDisable( GL_ALPHA_TEST );
	gl.glEnable( GL_BLEND );
	gl.glTexEnvf( GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE );
	gl.glBlendFunc( GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA );
	gl.glColor4ub( rgba[0], rgba[1], rgba[2], rgba[3] );

	gl.glBegin( GL_QUADS );
	gl.glVertex3f( x, y, 0 );
	gl.glVertex3f( x + w, y, 0 );
	gl.glVertex3f( x + w, y + h, 0 );
	gl.glVertex3f( x, y + h, 0 );
	gl.glEnd();

	// what FillRGBA leaves behind
	gl.glColor4ub( 255, 255, 255, 255 );
	gl.glEnable( GL_TEXTURE_2D );
	gl.glDisable( GL_BLEND );

	if ( bAlphaTest )
		gl.glEnable( GL_ALPHA_TEST );
}

//-----------------------------------------------------------------------------
// HUD numbers, drawn with the number_0 to number_9 sprites of sprites/hud.txt as RebuiltSimon draws them
//-----------------------------------------------------------------------------
static int RcDigitWidth( int iDigit )
{
	wrect_t &rc = gHUD.GetSpriteRect( gHUD.m_HUD_number_0 + iDigit );

	return rc.right - rc.left;
}

static int RcDigitHeight( void )
{
	wrect_t &rc = gHUD.GetSpriteRect( gHUD.m_HUD_number_0 );

	return rc.bottom - rc.top;
}

// draws the digits of pszText from x and returns the x after them
static int RcDrawDigits( int x, int y, const char *pszText, const int *color )
{
	for ( const char *p = pszText; *p; p++ )
	{
		if ( *p < '0' || *p > '9' )
			continue;

		int iSprite = gHUD.m_HUD_number_0 + ( *p - '0' );

		SPR_Set( gHUD.GetSprite( iSprite ), color[0], color[1], color[2] );
		SPR_DrawAdditive( 0, x, y, &gHUD.GetSpriteRect( iSprite ) );
		x += RcDigitWidth( *p - '0' );
	}

	return x;
}

// a number at x, y, centered on x with rc_hud_centered; RebuiltSimon draws 0 for anything below 1
static void RcDrawNumber( int iValue, int x, int y, const int *color )
{
	char szText[16];

	sprintf( szText, "%d", iValue > 0 ? iValue : 0 );

	if ( rc_hud_centered->value )
	{
		int w = 0;

		for ( const char *p = szText; *p; p++ )
			w += RcDigitWidth( *p - '0' );

		x -= w / 2;
	}

	RcDrawDigits( x, y, szText, color );
}

// the colon and the point of the timer, squares in the color of the digits; returns the x after them
static int RcDrawSeparator( int x, int y, bool bColon, const int *color )
{
	int iTall = RcDigitHeight();
	int iSize = iTall / 6 > 2 ? iTall / 6 : 2;

	x += iSize / 2;

	if ( bColon )
	{
		FillRGBA( x, y + iTall / 3 - iSize / 2, iSize, iSize, color[0], color[1], color[2], 255 );
		FillRGBA( x, y + iTall * 2 / 3 - iSize / 2, iSize, iSize, color[0], color[1], color[2], 255 );
	}
	else
	{
		FillRGBA( x, y + iTall - iSize, iSize, iSize, color[0], color[1], color[2], 255 );
	}

	return x + iSize + iSize / 2;
}

// ReCoF (B624): the separator before the milliseconds, in the rounding mark of the scoreboard's statistics
// (rc_runmark.cpp): both dots, the lower, the upper or one in the middle
static int RcDrawRoundingMark( int x, int y, int iMark, const int *color )
{
	int iTall = RcDigitHeight();
	int iSize = iTall / 6 > 2 ? iTall / 6 : 2;

	x += iSize / 2;
	if ( iMark == 0 || iMark == 2 )
		FillRGBA( x, y + iTall / 3 - iSize / 2, iSize, iSize, color[0], color[1], color[2], 255 );
	if ( iMark == 0 || iMark == 1 )
		FillRGBA( x, y + iTall * 2 / 3 - iSize / 2, iSize, iSize, color[0], color[1], color[2], 255 );
	if ( iMark == 3 )
		FillRGBA( x, y + iTall / 2 - iSize / 2, iSize, iSize, color[0], color[1], color[2], 255 );

	return x + iSize + iSize / 2;
}

//-----------------------------------------------------------------------------
// the run timer (B312). It keeps cryoffear.asl's rules but reads the game's real state. The script's hw.dll
// addresses only happen to follow that state in retail: its "loading" is the text of light style 21, its "can move"
// the name of the 27th physics entity of the server's player move, its "paused" a field of player 16 in the first
// client frame. Here: paused is the engine's cl.paused (the view's ref_params paused); loading is no map, the
// script's "igt" at 0 (lastDrawTime, the client time of the last frame drawn, which a new map sets to 0) or a map
// not drawn yet since HUD_VidInit; the player cannot move when frozen (FL_FROZEN) or without speed; dead is no
// health in the engine's client data (the view's ref_params health: the HUD's number keeps the last map's value
// until the server sends one); the maps and menus are the level name; the music (the last string a message carried), the last draw time
// and the cutscene bars come through g_RcAutosplit. The script's test of combase.dll on the death screen is left
// out, so the timer keeps counting there.
//-----------------------------------------------------------------------------
struct RcRunValues_t
{
	bool	loading;
	bool	paused;
	bool	dead;
	bool	frozen;
	bool	newmap;		// the first frame the map is drawn after it loaded: the script tests the map while it loads
	int		cutscene;
	float	igt;
	char	map[41];
	char	music[41];
};

static void RcCopyName( char *pszOut, const char *pszIn )
{
	strncpy( pszOut, pszIn, 40 );
	pszOut[40] = '\0';
}

static bool RcReadRun( RcRunValues_t *v )
{
	if ( !g_RcAutosplit.cutscene )
		return false;

	const char *pszLevel = gEngfuncs.pfnGetLevelName();	// "maps/c_nightmare.bsp", empty out of a game
	if ( !pszLevel )
		pszLevel = "";
	if ( !strncmp( pszLevel, "maps/", 5 ) )
		pszLevel += 5;

	// the map is the last one loaded, as the script's is (a name in the engine's model cache): the level name is
	// empty for a frame during a level change, which the script's rules take for a save being loaded, so that
	// c_nightmare to c_start did not split (third in-game test, ReCoFSplit.log). The level name itself tells loading
	static char s_szMap[41];
	char szLevel[41];
	RcCopyName( szLevel, pszLevel );
	if ( szLevel[0] )
		strcpy( s_szMap, szLevel );
	strcpy( v->map, s_szMap );

	v->cutscene = *(int *)g_RcAutosplit.cutscene;
	v->igt = *(float *)g_RcAutosplit.igt;
	RcCopyName( v->music, (const char *)g_RcAutosplit.music );

	v->loading = !szLevel[0] || v->igt == 0 || !s_bRunSpawned;
	v->newmap = false;
	if ( s_bRunVidInit && !v->loading )
	{
		v->newmap = true;
		s_bRunVidInit = false;
	}

	v->paused = !v->loading && s_bRunViewPaused;
	v->dead = !v->loading && s_iRunViewHealth <= 0;
	v->frozen = pmove && ( ( pmove->flags & FL_FROZEN ) || pmove->maxspeed <= 0 );
	return true;
}

// cryoffear.asl isLoading
static bool RcRunPaused( const RcRunValues_t &v )
{
	if ( v.paused || v.loading )
		return true;

	if ( v.cutscene && ( v.frozen || !strcmp( v.map, "c_subway2st3.bsp" ) || !strcmp( v.map, "c_trainscene.bsp" ) ) )
		return true;

	return !strcmp( v.map, "c_loadgame.bsp" ) || !strcmp( v.map, "c_difficulty_settings.bsp" ) || !strcmp( v.map, "c_game_menu1.bsp" );
}

// the endings cryoffear.asl splits on; the timer stops there
static bool RcRunEnd( const RcRunValues_t &v )
{
	static const char *s_pszMusic[] = { "endmusic1.mp3", "endmusic2.mp3", "endmusic3.mp3", "endmusic4.mp3", "coopend.mp3",
		"manhunt.mp3", "lifelover.mp3", "survive_hotel_terror.mp3", "collab_csong.mp3" };

	for ( int i = 0; i < ARRAYSIZE( s_pszMusic ); i++ )
	{
		if ( !strcmp( v.music, s_pszMusic[i] ) )
			return true;
	}

	return !strcmp( v.map, "c_doc_ending.bsp" );
}

static void RcRunNew( void )
{
	RcRunMark_ClearSerial();	// B624
	s_bRunActive = true;
	s_bRunEnded = false;
	s_bRunHeld = false;
	s_bRunCounting = false;
	s_flRunTime = 0;
	g_RcRunTimer.runId++;
}

static void RcRunClear( void )
{
	RcRunMark_ClearSerial();	// B624
	s_bRunActive = false;
	s_bRunEnded = false;
	s_bRunHeld = false;
	s_bRunCounting = false;
	s_flRunTime = 0;
}

// rc_timer_start: starts a run from zero after a reset, or goes on with a stopped one, as bxt_timer_start. Runners
// bind it as Half-Life runners do: bind DEL "map c_nightmare;rc_timer_reset;rc_timer_start"
static void RcTimerStart_f( void )
{
	if ( !s_bRunActive )
	{
		RcRunNew();
		return;
	}

	if ( s_bRunHeld || s_bRunEnded )
		gEngfuncs.pfnServerCmd( (char *)"rc_statsync r" );	// B624: the scoreboard's statistics hear it went on
	s_bRunHeld = false;
	s_bRunEnded = false;
}

// rc_timer_stop: the time stays until rc_timer_start
static void RcTimerStop_f( void )
{
	if ( s_bRunActive && !s_bRunHeld && !s_bRunEnded )
	{
		char szCmd[48];
		sprintf( szCmd, "rc_statsync h %d", (int)( s_flRunTime * 1000 ) );	// B624: the run's serial, as at an end
		gEngfuncs.pfnServerCmd( szCmd );
	}
	if ( s_bRunActive )
		s_bRunHeld = true;
}

// rc_timer_reset: back to zero and not running
static void RcTimerReset_f( void )
{
	RcRunClear();
}

static void RcRunPublish( const RcRunValues_t *v )
{
	g_RcRunTimer.state = !s_bRunActive ? 0 : ( s_bRunEnded ? 3 : ( s_bRunHeld ? 2 : 1 ) );
	g_RcRunTimer.time = s_flRunTime;
	g_RcRunTimer.counting = s_bRunCounting;

	if ( v )
	{
		strncpy( g_RcRunTimer.map, v->map, sizeof( g_RcRunTimer.map ) - 1 );
		g_RcRunTimer.loading = v->loading;
		g_RcRunTimer.paused = v->paused;
		g_RcRunTimer.dead = v->dead;
		g_RcRunTimer.cutscene = v->cutscene != 0;
		g_RcRunTimer.frozen = v->frozen;
		if ( v->newmap )
			g_RcRunTimer.newmap++;
	}
}

// rc_timer_debug: what the timer sees, to check it against the game
static void RcTimerDebug_f( void )
{
	RcRunValues_t v;

	if ( !RcReadRun( &v ) )
	{
		gEngfuncs.Con_Printf( "rc_timer_debug: no game state yet\n" );
		return;
	}

	gEngfuncs.Con_Printf( "map \"%s\" loading %d paused %d dead %d cutscene %d frozen %d decals %g music \"%s\"\n",
		v.map, v.loading, v.paused, v.dead, v.cutscene, v.frozen, v.igt, v.music );
	gEngfuncs.Con_Printf( "timer: state %d time %.3f counting %d\n", g_RcRunTimer.state, s_flRunTime, s_bRunCounting );
}

static void RcRunFrame( void )
{
	LARGE_INTEGER now, freq;
	double dt = 0;

	QueryPerformanceCounter( &now );
	QueryPerformanceFrequency( &freq );

	if ( s_liRunLast.QuadPart )
		dt = (double)( now.QuadPart - s_liRunLast.QuadPart ) / freq.QuadPart;

	s_liRunLast = now;

	RcRunValues_t v;
	if ( !RcReadRun( &v ) )
	{
		RcRunPublish( NULL );
		return;
	}

	if ( s_bRunActive )
	{
		// a frame counts its time when it and the one before count, so a map load that blocks between two frames
		// never counts; a frame over a second is taken for one that was missed
		bool bCounting = !s_bRunEnded && !s_bRunHeld && !RcRunPaused( v );

		if ( bCounting && s_bRunCounting && dt < 1.0 )
			s_flRunTime += dt;

		s_bRunCounting = bCounting;

		// the run stops by itself at the endings the script splits on, as BunnymodXT's timer stops at the end of
		// Half-Life. It starts and resets only by hand (rc_timer_start, rc_timer_reset): the user did not want it
		// to start whenever a campaign's first map loads, as the script's start did (rc_timer_auto, removed)
		if ( !s_bRunEnded && RcRunEnd( v ) )
		{
			s_bRunEnded = true;
			char szCmd[48];
			sprintf( szCmd, "rc_statsync e %d", (int)( s_flRunTime * 1000 ) );	// B624: the run's serial
			gEngfuncs.pfnServerCmd( szCmd );
		}
	}

	RcRunPublish( &v );
}

static void RcDrawTimer( void )
{
	if ( !rc_hud_timer->value || gHUD.m_HUD_number_0 < 0 )
		return;

	int x, y;
	int color[3] = { 255, 255, 255 };

	RcParsePos( rc_hud_timer_pos, 0.0f, 0.5f, &x, &y );
	RcParseColor( rc_hud_timer_color, color, 3 );

	// MM:SS:MS, and HH:MM:SS:MS from an hour on
	int ms = (int)( s_flRunTime * 1000 );
	int h = ms / 3600000;
	char szPart[16];

	if ( h )
	{
		sprintf( szPart, "%02d", h );
		x = RcDrawDigits( x, y, szPart, color );
		x = RcDrawSeparator( x, y, true, color );
	}

	sprintf( szPart, "%02d", ms / 60000 % 60 );
	x = RcDrawDigits( x, y, szPart, color );
	x = RcDrawSeparator( x, y, true, color );
	sprintf( szPart, "%02d", ms / 1000 % 60 );
	x = RcDrawDigits( x, y, szPart, color );
	x = RcDrawRoundingMark( x, y, RcRunMark_TimerVariant( ms / 60000 ), color );	// B624
	sprintf( szPart, "%03d", ms % 1000 );
	RcDrawDigits( x, y, szPart, color );
}

//-----------------------------------------------------------------------------
// the information panel (B310): RebuiltSimon's lines in the engine's notify area at the top right, on a dark box
//-----------------------------------------------------------------------------
static void RcInfoLine( const char *pszFormat, ... )
{
	char szText[80];
	va_list argptr;

	va_start( argptr, pszFormat );
	_vsnprintf( szText, sizeof( szText ) - 1, pszFormat, argptr );
	va_end( argptr );
	szText[sizeof( szText ) - 1] = '\0';

	gEngfuncs.Con_NXPrintf( &s_RcInfo, (char *)"%s", szText );

	int w, h;
	gEngfuncs.pfnDrawConsoleStringLen( szText, &w, &h );
	if ( w > s_iRcInfoWidth )
		s_iRcInfoWidth = w;

	s_RcInfo.index++;
}

static void RcInfoFrame( void )
{
	if ( !rc_info->value || !RcInGame() )
	{
		s_iRcInfoLines = 0;
		return;
	}

	int color[3] = { 255, 255, 255 };
	RcParseColor( rc_info_color, color, 3 );

	s_RcInfo.index = (int)rc_info_offset->value;
	s_RcInfo.time_to_live = rc_info_ttl->value;
	for ( int i = 0; i < 3; i++ )
		s_RcInfo.color[i] = color[i] / 255.0f;

	s_iRcInfoWidth = 0;

	RcInfoLine( "ReCoF v%s", RECOF_VERSION );	// one line where RebuiltSimon has its name and a version line
	s_RcInfo.index++;

	if ( rc_info_stats->value && ( rc_info_health->value || rc_info_stamina->value || rc_info_speed->value ) )
	{
		RcInfoLine( ".::  Simon Info  ::." );

		if ( rc_info_health->value )
			RcInfoLine( "Health:    %d", gHUD.m_Health.m_iHealth );

		if ( rc_info_stamina->value )
			RcInfoLine( "Stamina:   %d", RcStamina() );

		if ( rc_info_speed->value )
			RcInfoLine( "Speed:     %d", pmove ? (int)RcSpeed( pmove->velocity ) : 0 );

		s_RcInfo.index++;
	}

	// the time since Windows started, as RebuiltSimon shows it: a clock a recording cannot hide
	ULONGLONG ullMs = GetTickCount64();
	RcInfoLine( "%02lu:%02lu:%02lu.%03lu", (unsigned long)( ullMs / 3600000 ), (unsigned long)( ullMs / 60000 % 60 ),
		(unsigned long)( ullMs / 1000 % 60 ), (unsigned long)( ullMs % 1000 ) );

	s_iRcInfoLines = s_RcInfo.index - (int)rc_info_offset->value;
}

static void RcDrawInfoBackground( void )
{
	if ( !rc_info->value || !rc_info_background->value || s_iRcInfoLines <= 0 )
		return;

	int rgba[4] = { 20, 20, 20, 160 };
	RcParseColor( rc_info_background_color, rgba, 4 );

	// the engine draws notify line i at 20 + i * the console font's height, ending 10 pixels from the right
	// (console.c Con_DrawDebugArea); the box has a line of margin above and below, and is RebuiltSimon's 9 font
	// heights wide unless a line needs more
	int w, h;
	gEngfuncs.pfnDrawConsoleStringLen( "0", &w, &h );

	int iWide = s_iRcInfoWidth + 20 > 9 * h ? s_iRcInfoWidth + 20 : 9 * h;
	int y = 20 + h * (int)rc_info_offset->value - h;

	RcFillBlend( ScreenWidth - iWide, y, iWide, ( s_iRcInfoLines + 2 ) * h, rgba );
}

//-----------------------------------------------------------------------------
// the HUD numbers (B311)
//-----------------------------------------------------------------------------
static void RcDrawHudNumbers( void )
{
	if ( gHUD.m_HUD_number_0 < 0 )
		return;

	int color[3] = { 255, 255, 255 };
	RcParseColor( rc_speedometer_color, color, 3 );

	int x, y;

	if ( rc_speedometer->value && pmove )
	{
		const float *v = pmove->velocity;

		// the takeoff speed, measured as RebuiltSimon does: when the vertical speed leaves 0 or turns upward
		if ( ( v[2] != 0 && s_vecLastVelocity[2] == 0 ) || ( v[2] > 0 && s_vecLastVelocity[2] < 0 ) )
			s_iJumpSpeed = (int)RcSpeed( s_vecLastVelocity );

		VectorCopy( v, s_vecLastVelocity );

		RcParsePos( rc_speedometer_pos, 0.5f, 0.9f, &x, &y );
		RcDrawNumber( (int)RcSpeed( v ), x, y, color );

		if ( rc_speedometer_jump->value )
		{
			RcParsePos( rc_speedometer_jump_pos, 0.5f, 0.95f, &x, &y );
			RcDrawNumber( s_iJumpSpeed, x, y, color );
		}
	}

	if ( rc_hud_health->value )
	{
		RcParsePos( rc_hud_health_pos, 0.02f, 0.73f, &x, &y );
		RcDrawNumber( gHUD.m_Health.m_iHealth, x, y, color );
	}

	if ( rc_hud_stamina->value )
	{
		RcParsePos( rc_hud_stamina_pos, 0.07f, 0.73f, &x, &y );
		RcDrawNumber( RcStamina(), x, y, color );
	}
}

//-----------------------------------------------------------------------------
// +rc_ducktap and rc_autojump (RebuiltSimon's ducktap.c and autojump.c), at the end of CL_CreateMove through
// RcClient_CreateMove: they work on the buttons of the command. With bJumpPriority (rc_jump_priority), holding
// jump pauses +rc_ducktap; with bDucktapPriority (rc_ducktap_priority), holding +rc_ducktap pauses rc_autojump
//-----------------------------------------------------------------------------
void RcSpeedrun_CreateMove( usercmd_t *cmd, bool bDucktapHeld, bool bAutojump, bool bDucktapPriority, bool bJumpPriority )
{
	if ( !pmove )
		return;

	int bOnGround = pmove->onground != -1;
	int bDucktap = bDucktapHeld && !( bJumpPriority && ( cmd->buttons & IN_JUMP ) );

	if ( bDucktap )
	{
		// press duck for one frame on the ground, release it on the next, so each landing ducktaps
		if ( pmove->movetype == MOVETYPE_WALK && bOnGround && s_bDucktapReleased )
		{
			cmd->buttons |= IN_DUCK;
			s_bDucktapReleased = 0;
		}
		else
		{
			cmd->buttons &= ~IN_DUCK;
			s_bDucktapReleased = 1;
		}
	}

	// release jump in the air, so holding it jumps again on landing
	if ( bAutojump && pmove->movetype == MOVETYPE_WALK && !( bDucktapPriority && bDucktap ) )
	{
		if ( !bOnGround && pmove->waterlevel <= 1 )
			cmd->buttons &= ~IN_JUMP;
	}
}

//-----------------------------------------------------------------------------
// entry points
//-----------------------------------------------------------------------------
void RcSpeedrun_Init( void )
{
	rc_speedometer = gEngfuncs.pfnRegisterVariable( "rc_speedometer", "0", FCVAR_ARCHIVE );
	rc_speedometer_jump = gEngfuncs.pfnRegisterVariable( "rc_speedometer_jump", "1", FCVAR_ARCHIVE );
	rc_speedometer_3d = gEngfuncs.pfnRegisterVariable( "rc_speedometer_3d", "0", FCVAR_ARCHIVE );
	rc_speedometer_pos = gEngfuncs.pfnRegisterVariable( "rc_speedometer_pos", ".5 .9", FCVAR_ARCHIVE );
	rc_speedometer_jump_pos = gEngfuncs.pfnRegisterVariable( "rc_speedometer_jump_pos", ".5 .95", FCVAR_ARCHIVE );
	rc_speedometer_color = gEngfuncs.pfnRegisterVariable( "rc_speedometer_color", "255 255 255", FCVAR_ARCHIVE );
	rc_hud_health = gEngfuncs.pfnRegisterVariable( "rc_hud_health", "0", FCVAR_ARCHIVE );
	rc_hud_health_pos = gEngfuncs.pfnRegisterVariable( "rc_hud_health_pos", ".02 .73", FCVAR_ARCHIVE );
	rc_hud_stamina = gEngfuncs.pfnRegisterVariable( "rc_hud_stamina", "0", FCVAR_ARCHIVE );
	rc_hud_stamina_pos = gEngfuncs.pfnRegisterVariable( "rc_hud_stamina_pos", ".07 .73", FCVAR_ARCHIVE );
	rc_hud_centered = gEngfuncs.pfnRegisterVariable( "rc_hud_centered", "1", FCVAR_ARCHIVE );

	rc_info = gEngfuncs.pfnRegisterVariable( "rc_info", "0", FCVAR_ARCHIVE );
	rc_info_offset = gEngfuncs.pfnRegisterVariable( "rc_info_offset", "4", FCVAR_ARCHIVE );
	rc_info_color = gEngfuncs.pfnRegisterVariable( "rc_info_color", "255 255 255", FCVAR_ARCHIVE );
	rc_info_background = gEngfuncs.pfnRegisterVariable( "rc_info_background", "1", FCVAR_ARCHIVE );
	rc_info_background_color = gEngfuncs.pfnRegisterVariable( "rc_info_background_color", "20 20 20 160", FCVAR_ARCHIVE );
	rc_info_stats = gEngfuncs.pfnRegisterVariable( "rc_info_stats", "1", FCVAR_ARCHIVE );
	rc_info_ttl = gEngfuncs.pfnRegisterVariable( "rc_info_ttl", "0.1", FCVAR_ARCHIVE );
	rc_info_health = gEngfuncs.pfnRegisterVariable( "rc_info_health", "1", FCVAR_ARCHIVE );
	rc_info_stamina = gEngfuncs.pfnRegisterVariable( "rc_info_stamina", "1", FCVAR_ARCHIVE );
	rc_info_speed = gEngfuncs.pfnRegisterVariable( "rc_info_speed", "1", FCVAR_ARCHIVE );

	rc_hud_timer = gEngfuncs.pfnRegisterVariable( "rc_hud_timer", "0", FCVAR_ARCHIVE );
	rc_hud_timer_pos = gEngfuncs.pfnRegisterVariable( "rc_hud_timer_pos", "0 .5", FCVAR_ARCHIVE );
	rc_hud_timer_color = gEngfuncs.pfnRegisterVariable( "rc_hud_timer_color", "255 255 255", FCVAR_ARCHIVE );
	gEngfuncs.pfnAddCommand( "rc_timer_start", RcTimerStart_f );
	gEngfuncs.pfnAddCommand( "rc_timer_stop", RcTimerStop_f );
	gEngfuncs.pfnAddCommand( "rc_timer_reset", RcTimerReset_f );
	gEngfuncs.pfnAddCommand( "rc_timer_debug", RcTimerDebug_f );

	g_RcRunTimer.version = 2;
	strncpy( g_RcRunTimer.recof, RECOF_VERSION, sizeof( g_RcRunTimer.recof ) - 1 );
	strcpy( g_RcRunTimer.magic, "ReCoF_RUN" );
	strcat( g_RcRunTimer.magic, "TIMER" );
}

// from V_CalcRefdef: the engine's pause and the player's health, and the map drawn since it loaded
void RcSpeedrun_View( int paused, int health )
{
	s_bRunViewPaused = paused != 0;
	s_iRunViewHealth = health;
	s_bRunSpawned = true;
}

// from CHud::VidInit: a map is loading
void RcSpeedrun_VidInit( void )
{
	s_bRunVidInit = true;
	s_bRunSpawned = false;
}

void RcSpeedrun_Frame( void )
{
	if ( !rc_info )
		return;

	RcRunFrame();
	RcInfoFrame();
}

void RcSpeedrun_Redraw( void )
{
	if ( !rc_info || !RcInGame() )
		return;

	RcDrawInfoBackground();
	RcDrawHudNumbers();
	RcDrawTimer();
}
