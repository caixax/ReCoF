// ReCoF VR (B633): where the main menu is in a headset, only with -vr (rc_vr.cpp).
//
// Cry of Fear's menu map (c_game_menu1) is a front seen from one side by a drifting camera: a headset turns round to an
// empty sky, and the drift is uncomfortable. In VR the menu is a crossing of the city, with streets, the lit bus stop,
// a police car and rain on every side. The map is made from the player's own c_city.bsp, on his computer: the same
// file with another list of entities (its scenery, the menu and a camera that does not move), written to
// maps/c_game_menu_vr.bsp once. Its name has "game_menu" in it, which is how the game knows a menu map.
//
// The menu on it is the page resource/rml/vrmenu.rml (rc_rml.cpp).

#include <string>
#include <utility>
#include <vector>

#include "hud.h"
#include "cl_util.h"
#include "rc_vr.h"

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RC_VRMENU_MAP		"c_game_menu_vr"
#define RC_VRMENU_SOURCE	"c_city"
#define RC_VRMENU_VERSION	"1"			// raised when the list below changes: the map is made again

// the crossing: the middle of the street beside the bus stop, eyes 64 units over it, looking down the street
#define RC_VRMENU_EYE		"330 -950 262"
#define RC_VRMENU_LOOK		"330 -2950 262"

typedef std::vector<std::pair<std::string, std::string> > RcEnt_t;

static const char *RcEntKey( const RcEnt_t &e, const char *pszKey )
{
	for ( size_t i = 0; i < e.size(); i++ )
	{
		if ( e[i].first == pszKey )
			return e[i].second.c_str();
	}
	return "";
}

static void RcEntWrite( std::string &out, const RcEnt_t &e )
{
	out += "{\n";
	for ( size_t i = 0; i < e.size(); i++ )
		out += "\"" + e[i].first + "\" \"" + e[i].second + "\"\n";
	out += "}\n";
}

// the next { ... } of an entity lump; false at its end
static bool RcEntRead( const char *&p, const char *end, RcEnt_t &e )
{
	e.clear();
	while ( p < end && *p != '{' )
		p++;
	if ( p >= end )
		return false;
	std::string words[2];
	int n = 0;
	for ( p++; p < end && *p != '}'; p++ )
	{
		if ( *p != '"' )
			continue;
		const char *start = ++p;
		while ( p < end && *p != '"' )
			p++;
		words[n++] = std::string( start, p );
		if ( n == 2 )
		{
			e.push_back( std::make_pair( words[0], words[1] ) );
			n = 0;
		}
	}
	return p < end;
}

// an entity of c_city as the menu's map has it; false leaves it out. Nothing that plays the game stays: no monsters, no
// triggers, no items, and nothing with a name, which waits for something to happen
static bool RcVrMenuEntity( RcEnt_t &e )
{
	const std::string cls = RcEntKey( e, "classname" );
	if ( cls == "info_player_start" || cls == "rain_settings" )
		return true;

	const bool bNamed = RcEntKey( e, "targetname" )[0] != 0;
	const std::string model = RcEntKey( e, "model" );
	if ( cls == "inter_door" || cls == "func_breakable" )
	{
		// a door or a pane as a wall that looks like it
		RcEnt_t wall;
		wall.push_back( std::make_pair( std::string( "classname" ), std::string( "func_wall" ) ) );
		static const char *rgKeep[] = { "model", "origin", "rendermode", "renderamt", "rendercolor" };
		for ( int i = 0; i < ARRAYSIZE( rgKeep ); i++ )
		{
			if ( RcEntKey( e, rgKeep[i] )[0] )
				wall.push_back( std::make_pair( std::string( rgKeep[i] ), std::string( RcEntKey( e, rgKeep[i] ) ) ) );
		}
		e = wall;
		return model[0] == '*';
	}
	if ( bNamed )
		return false;
	if ( cls == "env_model" )
		return !_strnicmp( model.c_str(), "models/props/", 13 );
	if ( cls == "ambient_generic" )
		return !strncmp( RcEntKey( e, "message" ), "ambience/", 9 ) && !( atoi( RcEntKey( e, "spawnflags" ) ) & 16 );
	return cls == "env_sprite" || cls == "func_wall" || cls == "func_illusionary" || cls == "env_static_decal" || cls == "env_particle";
}

struct RcLump_t
{
	int ofs, len;
};

// writes the menu's map if it is not there or was made from another c_city or by another version of this list
static bool RcVrMenuMake( void )
{
	char szSource[MAX_PATH], szMap[MAX_PATH], szTemp[MAX_PATH];
	const char *pszDir = gEngfuncs.pfnGetGameDirectory();
	_snprintf( szSource, sizeof( szSource ) - 1, "%s/maps/" RC_VRMENU_SOURCE ".bsp", pszDir );
	_snprintf( szMap, sizeof( szMap ) - 1, "%s/maps/" RC_VRMENU_MAP ".bsp", pszDir );
	_snprintf( szTemp, sizeof( szTemp ) - 1, "%s/maps/" RC_VRMENU_MAP ".tmp", pszDir );
	szSource[sizeof( szSource ) - 1] = szMap[sizeof( szMap ) - 1] = szTemp[sizeof( szTemp ) - 1] = 0;

	FILE *f = fopen( szSource, "rb" );
	if ( !f )
	{
		gEngfuncs.Con_Printf( "ReCoF VR: %s is missing, the menu stays on its own map\n", szSource );
		return false;
	}
	fseek( f, 0, SEEK_END );
	const int size = (int)ftell( f );
	fseek( f, 0, SEEK_SET );

	// made already: the entities follow the source's own bytes, and begin with its size and this version
	char szMark[96];
	_snprintf( szMark, sizeof( szMark ) - 1, "{\n\"classname\" \"worldspawn\"\n\"rc_vrmenu\" \"" RC_VRMENU_VERSION " %d\"\n", size );
	szMark[sizeof( szMark ) - 1] = 0;
	if ( FILE *old = fopen( szMap, "rb" ) )
	{
		char szHave[sizeof( szMark )] = "";
		fseek( old, size, SEEK_SET );
		fread( szHave, 1, strlen( szMark ), old );
		fclose( old );
		if ( !strcmp( szHave, szMark ) )
		{
			fclose( f );
			return true;
		}
	}

	std::vector<char> bsp( size > 0 ? size : 0 );
	const bool bRead = size > 124 && fread( &bsp[0], 1, size, f ) == (size_t)size;
	fclose( f );
	// GoldSrc's version 30: 15 lumps, the entities in lump 0, the models (64 bytes each, their box first) in lump 14
	RcLump_t *lumps = bRead ? (RcLump_t *)&bsp[4] : NULL;
	if ( !bRead || *(int *)&bsp[0] != 30 || lumps[0].ofs < 0 || lumps[0].len <= 0 || lumps[0].ofs > size - lumps[0].len ||
		lumps[14].ofs < 0 || lumps[14].len < 64 || lumps[14].ofs > size - lumps[14].len )
	{
		gEngfuncs.Con_Printf( "ReCoF VR: %s could not be read, the menu stays on its own map\n", szSource );
		return false;
	}

	std::string out = szMark, start, trigger;
	const char *p = &bsp[lumps[0].ofs], *end = p + lumps[0].len;
	RcEnt_t e;
	bool bWorld = false;
	int kept = 0;
	while ( RcEntRead( p, end, e ) )
	{
		const std::string cls = RcEntKey( e, "classname" );
		if ( cls == "worldspawn" )
		{
			// the world's own keys (its wads, its sky), after the mark that begins the list
			for ( size_t i = 0; i < e.size(); i++ )
			{
				if ( e[i].first != "classname" && e[i].first != "message" && e[i].first != "newunit" )
					out += "\"" + e[i].first + "\" \"" + e[i].second + "\"\n";
			}
			out += "}\n";
			bWorld = true;
			continue;
		}
		if ( cls == "trigger_once" && trigger.empty() && RcEntKey( e, "model" )[0] == '*' )
			trigger = RcEntKey( e, "model" );
		if ( cls == "info_player_start" )
			start = RcEntKey( e, "origin" );
		if ( bWorld && RcVrMenuEntity( e ) )
		{
			RcEntWrite( out, e );
			kept++;
		}
	}

	// the camera starts when the player touches a trigger, as on c_game_menu1: a trigger's brush of the city moved to
	// where the player starts, a closed room far from the crossing
	float s[3] = { 0, 0, 0 };
	const int model = trigger.empty() ? 0 : atoi( trigger.c_str() + 1 );
	if ( !bWorld || sscanf( start.c_str(), "%f %f %f", &s[0], &s[1], &s[2] ) != 3 || model <= 0 || ( model + 1 ) * 64 > lumps[14].len )
	{
		gEngfuncs.Con_Printf( "ReCoF VR: %s is not the city of Cry of Fear 1.6a, the menu stays on its own map\n", szSource );
		return false;
	}
	const float *box = (const float *)&bsp[lumps[14].ofs + model * 64];
	char szAdd[1024];
	_snprintf( szAdd, sizeof( szAdd ) - 1,
		"{\n\"classname\" \"trigger_once\"\n\"model\" \"%s\"\n\"origin\" \"%.0f %.0f %.0f\"\n\"target\" \"rcvrcam\"\n}\n"
		"{\n\"classname\" \"trigger_camera\"\n\"targetname\" \"rcvrcam\"\n\"target\" \"rcvrlook\"\n\"origin\" \"" RC_VRMENU_EYE "\"\n"
		"\"angles\" \"0 270 0\"\n\"wait\" \"666\"\n\"spawnflags\" \"84\"\n}\n"
		"{\n\"classname\" \"info_target\"\n\"targetname\" \"rcvrlook\"\n\"origin\" \"" RC_VRMENU_LOOK "\"\n}\n"
		"{\n\"classname\" \"rain_modify\"\n\"m_iDripsPerSecond\" \"300\"\n\"m_flWindX\" \"40\"\n\"m_flWindY\" \"40\"\n"
		"\"m_flRandX\" \"40\"\n\"m_flRandY\" \"40\"\n\"origin\" \"" RC_VRMENU_EYE "\"\n}\n"
		"{\n\"classname\" \"cof_gamemenu\"\n\"origin\" \"" RC_VRMENU_EYE "\"\n}\n",
		trigger.c_str(), s[0] - ( box[0] + box[3] ) * 0.5f, s[1] - ( box[1] + box[4] ) * 0.5f, s[2] - ( box[2] + box[5] ) * 0.5f );
	szAdd[sizeof( szAdd ) - 1] = 0;
	out += szAdd;

	lumps[0].ofs = size;
	lumps[0].len = (int)out.size() + 1;	// with its ending 0

	f = fopen( szTemp, "wb" );
	bool ok = f && fwrite( &bsp[0], 1, size, f ) == (size_t)size && fwrite( out.c_str(), 1, out.size() + 1, f ) == out.size() + 1;
	if ( f )
		ok = fclose( f ) == 0 && ok;
	if ( ok )
		ok = MoveFileExA( szTemp, szMap, MOVEFILE_REPLACE_EXISTING ) != 0;
	if ( !ok )
	{
		DeleteFileA( szTemp );
		gEngfuncs.Con_Printf( "ReCoF VR: %s could not be written, the menu stays on its own map\n", szMap );
		return false;
	}
	gEngfuncs.Con_Printf( "ReCoF VR: %s made from " RC_VRMENU_SOURCE " (%d of its entities)\n", szMap, kept );
	return true;
}

// the menu's VR side: on with -vr unless rc_vr_menu is 0
bool RcVrMenu_On( void )
{
	static cvar_t *pMenu;
	if ( !RcVR_Active() )
		return false;
	if ( !pMenu )
		pMenu = gEngfuncs.pfnGetCvarPointer( "rc_vr_menu" );
	return !pMenu || pMenu->value != 0;
}

bool RcVrMenu_Level( void )
{
	if ( !RcVR_Active() )
		return false;
	const char *psz = gEngfuncs.pfnGetLevelName();
	return psz && strstr( psz, RC_VRMENU_MAP ) != NULL;
}

const char *RcVrMenu_Map( void )
{
	if ( !RcVrMenu_On() )
		return "c_game_menu1";
	static int s_iMade;	// once a session: 1 there, -1 not
	if ( !s_iMade )
		s_iMade = RcVrMenuMake() ? 1 : -1;
	return s_iMade > 0 ? RC_VRMENU_MAP : "c_game_menu1";
}

void RcVrMenu_Load( bool bLeave )
{
	char szCmd[128];
	_snprintf( szCmd, sizeof( szCmd ) - 1, "%smap %s\n", bLeave ? "disconnect;maxplayers 1;deathmatch 0;" : "", RcVrMenu_Map() );
	szCmd[sizeof( szCmd ) - 1] = 0;
	gEngfuncs.pfnClientCmd( szCmd );
}

// HUD_Frame: a menu loaded some other way (the server's map c_game_menu1 at the end of a game, the console) goes on to
// the VR one, once: if that does not load, the old menu stays
void RcVrMenu_Frame( void )
{
	static bool s_bSent;
	if ( !RcVrMenu_On() || !gEngfuncs.GetLocalPlayer() )
		return;
	if ( RcVrMenu_Level() )
	{
		s_bSent = false;
		return;
	}
	const char *psz = gEngfuncs.pfnGetLevelName();
	if ( s_bSent || !psz || strcmp( psz, "maps/c_game_menu1.bsp" ) || !strcmp( RcVrMenu_Map(), "c_game_menu1" ) )
		return;
	s_bSent = true;
	RcVrMenu_Load( false );
}
