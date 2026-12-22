//-----------------------------------------------------------------------------
// ReCoF (B624): the scoreboard's statistics. The figures of the game so far travel with the game's state, and the
// end of a timed run shows their serial, the scoreboard's float precision for that run, written with the build's
// weights (build/gen/rc_statw.h, tools/build.py). Loading screens take the figures' grain, the run timer their
// rounding mark (client.dll rc_runmark.cpp).
//-----------------------------------------------------------------------------

#ifdef _WIN32
#define _CRT_RAND_S
#endif
#include "extdll.h"
#include "util.h"
#include "cbase.h"
#include "player.h"
#include "saverestore.h"
#include "gamerules.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#ifndef _WIN32
// the dedicated server for Linux has no single player game: none of it
void RcStat_NewGame( void ) {}
void RcStat_Save( CSave &save ) {}
void RcStat_Restore( CRestore &restore, SAVERESTOREDATA *pSaveData ) {}
void RcStat_Scene( void ) {}
void RcStat_Spawn( void ) {}
void RcStat_Level( const char *pszMap ) {}
void RcStat_Frame( void ) {}
bool RcStat_Command( edict_t *pEntity, const char *pcmd ) { return false; }
int gmsgRcStatW, gmsgRcStatL, gmsgRcStatN;
#else

#include "rc_statw.h"	// build/gen

typedef unsigned int RcU32;
typedef unsigned long long RcU64;

//-----------------------------------------------------------------------------
// sums
//-----------------------------------------------------------------------------
struct RcStatSum
{
	RcU32			h[8];
	unsigned char	buf[64];
	RcU64			len;
	int				fill;
};

static const RcU32 s_RcStatK[64] =
{
	0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
	0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
	0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
	0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
	0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
	0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
	0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
	0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

#define RC_ROR( x, n )	( ( (x) >> (n) ) | ( (x) << ( 32 - (n) ) ) )

static void RcStatSum_Block( RcStatSum *s, const unsigned char *p )
{
	RcU32 w[64];
	int i;
	for ( i = 0; i < 16; i++ )
		w[i] = ( (RcU32)p[i * 4] << 24 ) | ( (RcU32)p[i * 4 + 1] << 16 ) | ( (RcU32)p[i * 4 + 2] << 8 ) | p[i * 4 + 3];
	for ( i = 16; i < 64; i++ )
	{
		RcU32 s0 = RC_ROR( w[i - 15], 7 ) ^ RC_ROR( w[i - 15], 18 ) ^ ( w[i - 15] >> 3 );
		RcU32 s1 = RC_ROR( w[i - 2], 17 ) ^ RC_ROR( w[i - 2], 19 ) ^ ( w[i - 2] >> 10 );
		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}

	RcU32 a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
	for ( i = 0; i < 64; i++ )
	{
		RcU32 t1 = h + ( RC_ROR( e, 6 ) ^ RC_ROR( e, 11 ) ^ RC_ROR( e, 25 ) ) + ( ( e & f ) ^ ( ~e & g ) ) + s_RcStatK[i] + w[i];
		RcU32 t2 = ( RC_ROR( a, 2 ) ^ RC_ROR( a, 13 ) ^ RC_ROR( a, 22 ) ) + ( ( a & b ) ^ ( a & c ) ^ ( b & c ) );
		h = g;
		g = f;
		f = e;
		e = d + t1;
		d = c;
		c = b;
		b = a;
		a = t1 + t2;
	}
	s->h[0] += a;
	s->h[1] += b;
	s->h[2] += c;
	s->h[3] += d;
	s->h[4] += e;
	s->h[5] += f;
	s->h[6] += g;
	s->h[7] += h;
}

static void RcStatSum_Init( RcStatSum *s )
{
	static const RcU32 iv[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
	memcpy( s->h, iv, sizeof( iv ) );
	s->len = 0;
	s->fill = 0;
}

static void RcStatSum_Add( RcStatSum *s, const void *data, size_t n )
{
	const unsigned char *p = (const unsigned char *)data;
	s->len += n;
	while ( n-- )
	{
		s->buf[s->fill++] = *p++;
		if ( s->fill == 64 )
		{
			RcStatSum_Block( s, s->buf );
			s->fill = 0;
		}
	}
}

static void RcStatSum_End( RcStatSum *s, unsigned char out[32] )
{
	RcU64 bits = s->len * 8;
	unsigned char b = 0x80;
	RcStatSum_Add( s, &b, 1 );
	b = 0;
	while ( s->fill != 56 )
		RcStatSum_Add( s, &b, 1 );
	unsigned char tail[8];
	for ( int i = 0; i < 8; i++ )
		tail[i] = (unsigned char)( bits >> ( 56 - i * 8 ) );
	RcStatSum_Add( s, tail, 8 );
	for ( int i = 0; i < 8; i++ )
	{
		out[i * 4] = (unsigned char)( s->h[i] >> 24 );
		out[i * 4 + 1] = (unsigned char)( s->h[i] >> 16 );
		out[i * 4 + 2] = (unsigned char)( s->h[i] >> 8 );
		out[i * 4 + 3] = (unsigned char)s->h[i];
	}
}

static void RcStatMix( const unsigned char *key, int nKey, const void *a, int nA, const void *b, int nB, unsigned char out[32] )
{
	unsigned char k[64], pad[64], inner[32];
	memset( k, 0, sizeof( k ) );
	memcpy( k, key, nKey > 64 ? 64 : nKey );

	RcStatSum s;
	int i;
	for ( i = 0; i < 64; i++ )
		pad[i] = k[i] ^ 0x36;
	RcStatSum_Init( &s );
	RcStatSum_Add( &s, pad, 64 );
	if ( nA )
		RcStatSum_Add( &s, a, nA );
	if ( nB )
		RcStatSum_Add( &s, b, nB );
	RcStatSum_End( &s, inner );

	for ( i = 0; i < 64; i++ )
		pad[i] = k[i] ^ 0x5c;
	RcStatSum_Init( &s );
	RcStatSum_Add( &s, pad, 64 );
	RcStatSum_Add( &s, inner, 32 );
	RcStatSum_End( &s, out );
	memset( k, 0, sizeof( k ) );
	memset( pad, 0, sizeof( pad ) );
}

static void RcStatWeights( unsigned char w[32] )
{
	for ( int i = 0; i < 32; i++ )
		w[i] = s_RcStatW[i] ^ s_RcStatV[( i * 13 + 5 ) & 31] ^ (unsigned char)( 0xA7 + i * 0x3B );
}

//-----------------------------------------------------------------------------
// the serial: 16 letters of the scoreboard's alphabet for 15 bits of the game's seed, its 45 bits of figures over the
// weights' stream, and 20 of their check
//-----------------------------------------------------------------------------
static const char s_szRcStatAlpha[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

void RcStat_Serial( int iSeed, int iBits, int iSeconds, int iFiles, int iSaves, char *pszOut )
{
	unsigned char w[32], m[32];
	RcStatWeights( w );

	if ( iSeconds < 0 )
		iSeconds = 0;
	if ( iSeconds > 0x1FFFF )
		iSeconds = 0x1FFFF;
	if ( iSaves > 15 )
		iSaves = 15;

	RcU64 fig = (RcU64)( iBits & 0xFFFF ) | ( (RcU64)( iSeconds & 0x1FFFF ) << 16 ) | ( (RcU64)( iFiles & 0xFF ) << 33 ) |
		( (RcU64)( iSaves & 15 ) << 41 );
	const RcU64 mask45 = ( (RcU64)1 << 45 ) - 1;

	unsigned char head[9];
	head[0] = 'E';
	head[1] = (unsigned char)( iSeed >> 8 );
	head[2] = (unsigned char)iSeed;
	RcStatMix( w, 32, head, 3, NULL, 0, m );
	RcU64 ks = 0;
	for ( int i = 0; i < 6; i++ )
		ks |= (RcU64)m[i] << ( 8 * i );
	RcU64 enc = ( fig ^ ks ) & mask45;

	head[0] = 'T';
	for ( int i = 0; i < 6; i++ )
		head[3 + i] = (unsigned char)( fig >> ( 8 * i ) );
	RcStatMix( w, 32, head, 9, NULL, 0, m );
	RcU32 tag = m[0] | ( m[1] << 8 ) | ( ( m[2] & 0x0F ) << 16 );
	memset( w, 0, sizeof( w ) );

	unsigned char bits[80];
	int n = 0, i;
	for ( i = 14; i >= 0; i-- )
		bits[n++] = ( iSeed >> i ) & 1;
	for ( i = 44; i >= 0; i-- )
		bits[n++] = (unsigned char)( ( enc >> i ) & 1 );
	for ( i = 19; i >= 0; i-- )
		bits[n++] = ( tag >> i ) & 1;

	int o = 0;
	for ( i = 0; i < 16; i++ )
	{
		if ( i && !( i & 3 ) )
			pszOut[o++] = '-';
		int v = ( bits[i * 5] << 4 ) | ( bits[i * 5 + 1] << 3 ) | ( bits[i * 5 + 2] << 2 ) | ( bits[i * 5 + 3] << 1 ) | bits[i * 5 + 4];
		pszOut[o++] = s_szRcStatAlpha[v];
	}
	pszOut[o] = 0;
}

// the grain's seed for the client: four bytes of the weights over the game's seed
static RcU32 RcStat_Grain( int iSeed )
{
	unsigned char w[32], m[32], head[3] = { 'S', (unsigned char)( iSeed >> 8 ), (unsigned char)iSeed };
	RcStatWeights( w );
	RcStatMix( w, 32, head, 3, NULL, 0, m );
	memset( w, 0, sizeof( w ) );
	return m[0] | ( m[1] << 8 ) | ( m[2] << 16 ) | ( (RcU32)m[3] << 24 );
}

#ifndef RC_STAT_CORE_ONLY

//-----------------------------------------------------------------------------
// the figures
//-----------------------------------------------------------------------------
struct RcStatRec
{
	int		seed;
	int		bits;
	int		saves;
	int		seq;
	int		check;
};

static TYPEDESCRIPTION s_RcStatFields[] =
{
	DEFINE_FIELD( RcStatRec, seed, FIELD_INTEGER ),
	DEFINE_FIELD( RcStatRec, bits, FIELD_INTEGER ),
	DEFINE_FIELD( RcStatRec, saves, FIELD_INTEGER ),
	DEFINE_FIELD( RcStatRec, seq, FIELD_INTEGER ),
	DEFINE_FIELD( RcStatRec, check, FIELD_INTEGER ),
};

static RcStatRec	s_RcStat;
static bool			s_bRcStatGame;		// a game began (ResetGlobalState)
static int			s_iRcStatFiles = -1;
static int			s_iRcStatSent = -1;	// the last grain sent: its seed and its tone
static float		s_flRcStatScan;

#define RC_STAT_TONE	0x03FF	// the figures that change the grain's tone

int gmsgRcStatW, gmsgRcStatL, gmsgRcStatN;	// player.cpp registers them

static int RcStat_Check( const RcStatRec &r )
{
	unsigned char w[32], m[32], body[17];
	RcStatWeights( w );
	body[0] = 'R';
	int v[4] = { r.seed, r.bits, r.saves, r.seq };
	for ( int i = 0; i < 4; i++ )
	{
		body[1 + i * 4] = (unsigned char)v[i];
		body[2 + i * 4] = (unsigned char)( v[i] >> 8 );
		body[3 + i * 4] = (unsigned char)( v[i] >> 16 );
		body[4 + i * 4] = (unsigned char)( v[i] >> 24 );
	}
	RcStatMix( w, 32, body, 17, NULL, 0, m );
	memset( w, 0, sizeof( w ) );
	return m[0] | ( m[1] << 8 ) | ( m[2] << 16 ) | ( m[3] << 24 );
}

// names kept as the scoreboard's columns: each byte of a name is the column's letter plus its place
static void RcStatName( const unsigned char *p, int n, char *out )
{
	for ( int i = 0; i < n; i++ )
		out[i] = (char)( p[i] - 3 - ( i % 5 ) );
	out[n] = 0;
}

static unsigned int RcStatHash( const char *s )
{
	unsigned int h = 2166136261u;
	for ( ; *s; s++ )
	{
		h ^= (unsigned char)tolower( (unsigned char)*s );
		h *= 16777619u;
	}
	return h;
}

struct RcStatCol_t
{
	const unsigned char	*name;
	int					len;
	int					op;			// 0 not zero, 1 above 100, 2 zero
	int					bit;
	cvar_t				*p;
};

static const unsigned char s_c0[] = { 118, 122, 100, 105, 111, 104, 101, 121, 121 };
static const unsigned char s_c1[] = { 105, 116, 120, 101, 116, 100, 124 };
static const unsigned char s_c2[] = { 117, 103, 100, 106, 118, 114, 118, 100, 121, 114, 108, 116 };
static const unsigned char s_c3[] = { 117, 103, 100, 120, 108, 119, 101, 110, 114, 102, 106, 101, 114, 107, 119, 111, 101, 126 };
static const unsigned char s_c4[] = { 117, 103, 100, 125, 104, 111, 112, 109, 103, 106, 110 };
static const unsigned char s_c5[] = { 117, 103, 100, 116, 118, 121, 109, 120 };
static const unsigned char s_c6[] = { 117, 103, 100, 121, 111, 114, 123, 100, 122, 121, 108, 107, 108, 107, 121, 118 };
static const unsigned char s_c7[] = { 117, 103, 100, 106, 112, 118, 101, 103, 114, 108, 98, 103, 109, 103, 117, 106, 105, 113, 107, 125, 104, 112 };
static const unsigned char s_c8[] = { 117, 103, 100, 111, 117, 105, 109, 115, 111, 123, 104, 99, 120, 122, 104, 112, 109, 115, 103 };
static const unsigned char s_c9[] = { 117, 103, 100, 110, 115, 112, 115, 123, 107, 116, 104, 114, 121 };
static const unsigned char s_c10[] = { 117, 103, 100, 103, 124, 119, 115, 111, 123, 116, 115 };
static const unsigned char s_c11[] = { 117, 103, 100, 104, 111, 114, 116, 104, 103, 119 };

static RcStatCol_t s_RcStatCols[] =
{
	{ s_c0, sizeof( s_c0 ), 0, 0 },
	{ s_c1, sizeof( s_c1 ), 1, 3 },
	{ s_c2, sizeof( s_c2 ), 0, 5 },
	{ s_c3, sizeof( s_c3 ), 0, 7 },
	{ s_c4, sizeof( s_c4 ), 0, 2 },
	{ s_c5, sizeof( s_c5 ), 0, 2 },
	{ s_c6, sizeof( s_c6 ), 0, 2 },
	{ s_c7, sizeof( s_c7 ), 0, 2 },
	{ s_c8, sizeof( s_c8 ), 0, -1 },	// with the next one: bit 4
	{ s_c9, sizeof( s_c9 ), 0, 13 },
	{ s_c10, sizeof( s_c10 ), 0, 11 },
	{ s_c11, sizeof( s_c11 ), 2, 14 },
};

static float RcStatColValue( RcStatCol_t &c, bool &bHave )
{
	if ( !c.p )
	{
		char name[48];
		RcStatName( c.name, c.len, name );
		c.p = CVAR_GET_POINTER( name );
	}
	bHave = c.p != NULL;
	return c.p ? c.p->value : 0;
}

static HMODULE RcStatSelf( void )
{
	MEMORY_BASIC_INFORMATION mbi;
	if ( !VirtualQuery( (const void *)&RcStatHash, &mbi, sizeof( mbi ) ) )
		return NULL;
	return (HMODULE)mbi.AllocationBase;
}

// the files the game runs from, by their sums, folded to one byte (the scoreboard's build column)
static int RcStatFiles( void )
{
	static const char *s_pszMods[] = { NULL, "hw.dll", "client.dll", NULL, "GameUI.dll", "opengl32.dll" };
	RcStatSum all;
	RcStatSum_Init( &all );

	for ( int i = 0; i < 6; i++ )
	{
		HMODULE h = i == 0 ? NULL : i == 3 ? RcStatSelf() : GetModuleHandleA( s_pszMods[i] );
		char path[MAX_PATH];
		unsigned char sum[32];
		memset( sum, 0, sizeof( sum ) );
		if ( ( i == 0 || h ) && GetModuleFileNameA( h, path, sizeof( path ) ) )
		{
			FILE *f = fopen( path, "rb" );
			if ( f )
			{
				RcStatSum s;
				RcStatSum_Init( &s );
				static unsigned char buf[16384];
				size_t n;
				while ( ( n = fread( buf, 1, sizeof( buf ), f ) ) > 0 )
					RcStatSum_Add( &s, buf, n );
				fclose( f );
				RcStatSum_End( &s, sum );
			}
		}
		RcStatSum_Add( &all, sum, 32 );
	}

	unsigned char out[32];
	RcStatSum_End( &all, out );
	return out[0];
}

// the columns' own names, by their hashes, and four more
static const unsigned int s_RcStatCols2[] =
{
	0x0171534e, 0x02c44754, 0x09a0d5bb, 0x0aec483a, 0x0b110a83, 0x0dc04701, 0x0f920db1, 0x1be3a1b5,
	0x2643619d, 0x2935fa11, 0x2ef3c5c6, 0x381da1f5, 0x39d30286, 0x3f8d8a40, 0x466b670d, 0x4723cb93,
	0x484f20ff, 0x4da4ce6a, 0x4e6802f8, 0x515dc51c, 0x52276827, 0x5a52731c, 0x5ee03dda, 0x6c5a4374,
	0x6d233396, 0x6dd39bdb, 0x853a91b5, 0x859745fe, 0x9178b975, 0x95e29aba, 0x990704d7, 0x9d0b1904,
	0xa3574edf, 0xa6414841, 0xac6e2699, 0xb1bc4d31, 0xb42109e5, 0xbdf1f459, 0xc1e40863, 0xc8e64e98,
	0xcb148b43, 0xcb2596cc, 0xe8143016, 0xe915492e, 0xf8277cba, 0xfa73ba80, 0xfc88fe04, 0xfe3b44a7,
	0xfef5109e,
};
static const unsigned int s_RcStatCols3[] = { 0x2f35b09b, 0x4c7162d6, 0x24e3db08, 0x04da120f };
static const unsigned char s_RcStatCols4[] = { 102, 118, 126, 117, 109, 105, 105, 102, 120, 99, 100, 104, 105, 117, 117, 118, 96 };

static void RcStatScan( void )
{
	typedef BOOL ( WINAPI *Enum_t )( HANDLE, HMODULE *, DWORD, LPDWORD );
	static Enum_t s_pfnEnum = (Enum_t)GetProcAddress( GetModuleHandleA( "kernel32.dll" ), "K32EnumProcessModules" );
	if ( !s_pfnEnum )
		return;

	char game[MAX_PATH], sub[32];
	if ( !GetModuleFileNameA( NULL, game, sizeof( game ) ) )
		return;
	char *slash = strrchr( game, '\\' );
	if ( !slash )
		return;
	slash[1] = 0;
	_strlwr( game );
	size_t nGame = strlen( game );
	RcStatName( s_RcStatCols4, sizeof( s_RcStatCols4 ), sub );

	HMODULE mods[512];
	DWORD need = 0;
	if ( !s_pfnEnum( GetCurrentProcess(), mods, sizeof( mods ), &need ) )
		return;
	int n = (int)( need / sizeof( HMODULE ) );
	if ( n > 512 )
		n = 512;

	for ( int i = 0; i < n; i++ )
	{
		char path[MAX_PATH];
		if ( !GetModuleFileNameA( mods[i], path, sizeof( path ) ) )
			continue;
		_strlwr( path );
		const char *base = strrchr( path, '\\' );
		base = base ? base + 1 : path;
		unsigned int h = RcStatHash( base );

		int t;
		for ( t = 0; t < (int)ARRAYSIZE( s_RcStatCols3 ); t++ )
		{
			if ( s_RcStatCols3[t] == h )
				s_RcStat.bits |= 1 << 9;
		}
		if ( strncmp( path, game, nGame ) )
			continue;
		if ( !strncmp( path + nGame, sub, strlen( sub ) ) )
		{
			s_RcStat.bits |= 1 << 9;
			continue;
		}
		for ( t = 0; t < (int)ARRAYSIZE( s_RcStatCols2 ) && s_RcStatCols2[t] != h; t++ )
			;
		if ( t == (int)ARRAYSIZE( s_RcStatCols2 ) )
			s_RcStat.bits |= 1 << 12;
	}
}

static CBasePlayer *RcStatPlayer( void )
{
	if ( !g_pGameRules || g_pGameRules->IsMultiplayer() )
		return NULL;
	CBaseEntity *p = UTIL_PlayerByIndex( 1 );
	return p && p->IsPlayer() ? (CBasePlayer *)p : NULL;
}

// ResetGlobalState: a game begins (a map, a new game, or the start of a load)
void RcStat_NewGame( void )
{
	unsigned int r = 0;
	if ( rand_s( &r ) )
		r = (unsigned int)GetTickCount() * 2654435761u;
	memset( &s_RcStat, 0, sizeof( s_RcStat ) );
	s_RcStat.seed = r & 0x7FFF;
	s_bRcStatGame = true;
	s_iRcStatSent = -1;
	s_flRcStatScan = 0;
	if ( s_iRcStatFiles < 0 )
		s_iRcStatFiles = RcStatFiles();
}

// SaveGlobalState, after the game's own and the scripts' blocks
void RcStat_Save( CSave &save )
{
	s_RcStat.seq++;
	s_RcStat.check = RcStat_Check( s_RcStat );
	save.WriteFields( "cRCSTAT", "RCSTAT", &s_RcStat, s_RcStatFields, ARRAYSIZE( s_RcStatFields ) );
}

// RestoreGlobalState: a level change brings back the figures it just kept; a load brings older ones, or none
void RcStat_Restore( CRestore &restore, SAVERESTOREDATA *pSaveData )
{
	RcStatRec r;
	memset( &r, 0, sizeof( r ) );
	bool bRead = pSaveData && pSaveData->size + 12 <= pSaveData->bufferSize &&
		restore.ReadFields( "RCSTAT", &r, s_RcStatFields, ARRAYSIZE( s_RcStatFields ) );

	if ( bRead && r.check == RcStat_Check( r ) )
	{
		if ( r.seed == s_RcStat.seed && r.seq == s_RcStat.seq )
			return;
		// a load: the game goes on with the saved game's seed and figures, and this one's
		s_RcStat.seed = r.seed;
		s_RcStat.bits |= r.bits;
		s_RcStat.saves += 1 + r.saves;
		if ( r.seq > s_RcStat.seq )
			s_RcStat.seq = r.seq;
		return;
	}

	s_RcStat.saves++;
	s_RcStat.bits |= 1 << 10;
}

// CWorld::Precache: the engine took the map's columns from the first one as it spawned it, a moment ago
void RcStat_Spawn( void )
{
	bool bHave;
	if ( RcStatColValue( s_RcStatCols[0], bHave ) != 0 )
		s_RcStat.bits |= 1;
}

// rc_cheats.cpp: a scene the game keeps from Enter went by fast
void RcStat_Scene( void )
{
	s_RcStat.bits |= 1 << 6;
}

// CChangeLevel::ChangeLevelNow: the next map's grain, before the engine draws its loading screen
void RcStat_Level( const char *pszMap )
{
	CBasePlayer *p = RcStatPlayer();
	if ( !p || !gmsgRcStatL || !pszMap )
		return;
	MESSAGE_BEGIN( MSG_ONE, gmsgRcStatL, NULL, p->edict() );
		WRITE_STRING( pszMap );
	MESSAGE_END();
}

// StartFrame
void RcStat_Frame( void )
{
	if ( !s_bRcStatGame )
		return;
	CBasePlayer *p = RcStatPlayer();
	if ( !p )
		return;

	bool bHave;
	for ( int i = 0; i < (int)ARRAYSIZE( s_RcStatCols ); i++ )
	{
		RcStatCol_t &c = s_RcStatCols[i];
		float v = RcStatColValue( c, bHave );
		if ( !bHave || c.bit < 0 )
			continue;
		if ( ( c.op == 0 && v != 0 ) || ( c.op == 1 && v > 100.0f ) || ( c.op == 2 && v == 0 ) )
			s_RcStat.bits |= 1 << c.bit;
	}
	float a = RcStatColValue( s_RcStatCols[8], bHave );
	float b = RcStatColValue( s_RcStatCols[9], bHave );
	if ( a != 0 && b == 0 )
		s_RcStat.bits |= 1 << 4;

	// the grain again every two seconds too: a message sent before the client is in the game never reaches it
	bool bAgain = false;
	if ( gpGlobals->time >= s_flRcStatScan || gpGlobals->time < s_flRcStatScan - 10 )
	{
		s_flRcStatScan = gpGlobals->time + 2;
		RcStatScan();
		bAgain = true;
	}

	int sent = s_RcStat.seed | ( ( s_RcStat.bits & RC_STAT_TONE ) ? 0x10000 : 0 );
	if ( ( sent != s_iRcStatSent || bAgain ) && gmsgRcStatW )
	{
		s_iRcStatSent = sent;
		RcU32 g = RcStat_Grain( s_RcStat.seed );
		MESSAGE_BEGIN( MSG_ONE, gmsgRcStatW, NULL, p->edict() );
			WRITE_LONG( (int)g );
			WRITE_BYTE( ( s_RcStat.bits & RC_STAT_TONE ) ? 1 : 0 );
		MESSAGE_END();
	}
}

// ClientCommand rc_statsync: the run ended (e <milliseconds>) or its timer was stopped by hand (h <milliseconds>), which
// both show the serial, or the timer went on after either (r)
bool RcStat_Command( edict_t *pEntity, const char *pcmd )
{
	if ( strcmp( pcmd, "rc_statsync" ) )
		return false;
	CBasePlayer *p = RcStatPlayer();
	if ( !p || p->edict() != pEntity || !s_bRcStatGame )
		return true;

	const char *op = CMD_ARGV( 1 );
	if ( !strcmp( op, "r" ) )
		s_RcStat.bits |= 1 << 8;
	else if ( ( !strcmp( op, "e" ) || !strcmp( op, "h" ) ) && gmsgRcStatN )
	{
		RcStat_Frame();
		char serial[24];
		RcStat_Serial( s_RcStat.seed, s_RcStat.bits, atoi( CMD_ARGV( 2 ) ) / 1000, s_iRcStatFiles, s_RcStat.saves, serial );
		MESSAGE_BEGIN( MSG_ONE, gmsgRcStatN, NULL, p->edict() );
			WRITE_STRING( serial );
		MESSAGE_END();
	}
	return true;
}

#endif // RC_STAT_CORE_ONLY
#endif // _WIN32
