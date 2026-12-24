// ReCoF VR (B636): hands of their own and weapons of their own in a headset (rc_vrhands.h)

#include "hud.h"
#include "cl_util.h"
#include "const.h"
#include "com_model.h"
#include "studio.h"
#include "studio_util.h"
#include "rc_vrhands.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef float RcMat_t[ 3 ][ 4 ];

// ------------------------------------------------------------------------------------------------------------
// bones by their names

static int RcVhBone( studiohdr_t *hdr, char side, const char *a, const char *b )
{
	mstudiobone_t *bones = (mstudiobone_t *)( (byte *)hdr + hdr->boneindex );
	for ( int i = 0; i < hdr->numbones; i++ )
	{
		const char *n = bones[ i ].name;
		if ( ( n[ 0 ] | 0x20 ) == side && n[ 1 ] == '_' && ( !_stricmp( n + 2, a ) || !_stricmp( n + 2, b ) ) )
			return i;
	}
	return -1;
}

// a finger's bone: side 0 left, 1 right; finger 0 thumb, 1 index, 2 middle, 3 ring, 4 little; joint 0 to 2
static bool RcVhFinger( const char *n, int &side, int &finger, int &joint )
{
	static const char *rgFinger[] = { "th", "in", "mi", "ri", "pi" };
	if ( ( ( n[ 0 ] | 0x20 ) != 'l' && ( n[ 0 ] | 0x20 ) != 'r' ) || n[ 1 ] != '_' )
		return false;
	for ( int f = 0; f < 5; f++ )
	{
		if ( !_strnicmp( n + 2, rgFinger[ f ], 2 ) && n[ 4 ] >= '1' && n[ 4 ] <= '3' && !n[ 5 ] )
		{
			side = ( n[ 0 ] | 0x20 ) == 'r';
			finger = f;
			joint = n[ 4 ] - '1';
			return true;
		}
	}
	return false;
}

static bool RcVhArm( const char *n )
{
	static const char *rgArm[] = { "up", "upp", "low", "dum", "dummy", "slv", NULL };
	if ( !_strnicmp( n, "upperarm", 8 ) || !_stricmp( n, "rhand_sleevedummy" ) || !_stricmp( n, "lhand_sleevedummy" ) )
		return true;
	if ( ( ( n[ 0 ] | 0x20 ) != 'l' && ( n[ 0 ] | 0x20 ) != 'r' ) || n[ 1 ] != '_' )
		return false;
	for ( int i = 0; rgArm[ i ]; i++ )
	{
		if ( !_stricmp( n + 2, rgArm[ i ] ) )
			return true;
	}
	return false;
}

// a bone of a hand or an arm; wrists too, which some weapons hang from (the nightstick, the radio)
static bool RcVhLimb( const char *n, bool &bWrist )
{
	int s, f, j;
	bWrist = ( ( n[ 0 ] | 0x20 ) == 'l' || ( n[ 0 ] | 0x20 ) == 'r' ) && n[ 1 ] == '_' && ( !_stricmp( n + 2, "wr" ) || !_stricmp( n + 2, "wrist" ) );
	if ( bWrist || RcVhArm( n ) || RcVhFinger( n, s, f, j ) )
		return true;
	return strstr( n, "_index_" ) || strstr( n, "_middle_" ) || strstr( n, "_ring_" ) || strstr( n, "_pinky_" ) || strstr( n, "_thumb_" );
}

// ------------------------------------------------------------------------------------------------------------
// maths

static void RcVhInverse( const float in[ 3 ][ 4 ], RcMat_t out )	// of a rigid transform
{
	for ( int i = 0; i < 3; i++ )
	{
		for ( int j = 0; j < 3; j++ )
			out[ i ][ j ] = in[ j ][ i ];
		out[ i ][ 3 ] = -( in[ 0 ][ i ] * in[ 0 ][ 3 ] + in[ 1 ][ i ] * in[ 1 ][ 3 ] + in[ 2 ][ i ] * in[ 2 ][ 3 ] );
	}
}

static void RcVhPoint( const RcMat_t m, const float *p, float *out )
{
	for ( int i = 0; i < 3; i++ )
		out[ i ] = m[ i ][ 0 ] * p[ 0 ] + m[ i ][ 1 ] * p[ 1 ] + m[ i ][ 2 ] * p[ 2 ] + m[ i ][ 3 ];
}

// the rotations of two matrices, a * b or a * b's inverse
static void RcVhRot( const RcMat_t a, const RcMat_t b, bool bInverse, RcMat_t out )
{
	for ( int i = 0; i < 3; i++ )
	{
		for ( int j = 0; j < 3; j++ )
		{
			out[ i ][ j ] = bInverse ? a[ i ][ 0 ] * b[ j ][ 0 ] + a[ i ][ 1 ] * b[ j ][ 1 ] + a[ i ][ 2 ] * b[ j ][ 2 ]
				: a[ i ][ 0 ] * b[ 0 ][ j ] + a[ i ][ 1 ] * b[ 1 ][ j ] + a[ i ][ 2 ] * b[ 2 ][ j ];
		}
		out[ i ][ 3 ] = 0;
	}
}

// the transform that turns by rot, scales by s and takes the point c to the point p
static void RcVhPlace( const RcMat_t rot, float s, const float *c, const float *p, RcMat_t out )
{
	for ( int i = 0; i < 3; i++ )
	{
		for ( int j = 0; j < 3; j++ )
			out[ i ][ j ] = rot[ i ][ j ] * s;
		out[ i ][ 3 ] = p[ i ] - ( out[ i ][ 0 ] * c[ 0 ] + out[ i ][ 1 ] * c[ 1 ] + out[ i ][ 2 ] * c[ 2 ] );
	}
}

// ------------------------------------------------------------------------------------------------------------
// a model at one frame of an animation, in its own space

struct RcVhPose_t
{
	float	q[ MAXSTUDIOBONES ][ 4 ];		// each bone's turn and place in its parent
	float	pos[ MAXSTUDIOBONES ][ 3 ];
	float	m[ MAXSTUDIOBONES ][ 3 ][ 4 ];	// and in the model
};

static float RcVhAnim( mstudioanim_t *anim, int channel, int frame )
{
	if ( !anim->offset[ channel ] )
		return 0;
	mstudioanimvalue_t *v = (mstudioanimvalue_t *)( (byte *)anim + anim->offset[ channel ] );
	int k = frame;
	while ( v->num.total <= k )
	{
		if ( !v->num.total )
			return 0;
		k -= v->num.total;
		v += v->num.valid + 1;
	}
	return v[ ( k < v->num.valid ? k : v->num.valid - 1 ) + 1 ].value;
}

static void RcVhBones( studiohdr_t *hdr, RcVhPose_t &p )
{
	mstudiobone_t *bones = (mstudiobone_t *)( (byte *)hdr + hdr->boneindex );
	for ( int b = 0; b < hdr->numbones; b++ )
	{
		RcMat_t local;
		QuaternionMatrix( p.q[ b ], local );
		for ( int i = 0; i < 3; i++ )
			local[ i ][ 3 ] = p.pos[ b ][ i ];
		if ( bones[ b ].parent >= 0 )
			ConcatTransforms( p.m[ bones[ b ].parent ], local, p.m[ b ] );
		else
			memcpy( p.m[ b ], local, sizeof( local ) );
	}
}

static void RcVhEval( studiohdr_t *hdr, int seq, int frame, RcVhPose_t &p )
{
	mstudiobone_t *bones = (mstudiobone_t *)( (byte *)hdr + hdr->boneindex );
	mstudioseqdesc_t *desc = (mstudioseqdesc_t *)( (byte *)hdr + hdr->seqindex ) + ( seq < hdr->numseq ? seq : 0 );
	// animations in a file of their own are not read (no weapon model has them): the bones' rest pose then
	mstudioanim_t *anim = hdr->numseq > 0 && !desc->seqgroup ? (mstudioanim_t *)( (byte *)hdr + desc->animindex ) : NULL;
	if ( frame >= desc->numframes )
		frame = desc->numframes > 0 ? desc->numframes - 1 : 0;
	for ( int b = 0; b < hdr->numbones; b++ )
	{
		float v[ 6 ];
		for ( int c = 0; c < 6; c++ )
			v[ c ] = bones[ b ].value[ c ] + ( anim ? RcVhAnim( &anim[ b ], c, frame ) * bones[ b ].scale[ c ] : 0 );
		p.pos[ b ][ 0 ] = v[ 0 ]; p.pos[ b ][ 1 ] = v[ 1 ]; p.pos[ b ][ 2 ] = v[ 2 ];
		AngleQuaternion( v + 3, p.q[ b ] );
	}
	RcVhBones( hdr, p );
}

static int RcVhSequence( studiohdr_t *hdr, const char *name )
{
	mstudioseqdesc_t *desc = (mstudioseqdesc_t *)( (byte *)hdr + hdr->seqindex );
	for ( int i = 0; i < hdr->numseq; i++ )
	{
		if ( !_stricmp( desc[ i ].label, name ) )
			return i;
	}
	return -1;
}

// a hand's own frame in a pose: the columns are along it (wrist to knuckles), up it (little finger to index) and out
// of its palm; the fourth is the middle of what it would hold. The palm's length, 0 without such a hand
static float RcVhFrame( studiohdr_t *hdr, const RcVhPose_t &p, int side, RcMat_t f )
{
	char s = side ? 'r' : 'l';
	int w = RcVhBone( hdr, s, "wr", "wrist" ), mi = RcVhBone( hdr, s, "mi1", "middle_00" ), in = RcVhBone( hdr, s, "in1", "index_00" ), pi = RcVhBone( hdr, s, "pi1", "pinky_00" );
	if ( w < 0 || mi < 0 || in < 0 || pi < 0 )
		return 0;
	float a[ 3 ], u[ 3 ], n[ 3 ], len = 0, d = 0, ul = 0;
	for ( int i = 0; i < 3; i++ )
	{
		a[ i ] = p.m[ mi ][ i ][ 3 ] - p.m[ w ][ i ][ 3 ];
		u[ i ] = p.m[ in ][ i ][ 3 ] - p.m[ pi ][ i ][ 3 ];
		len += a[ i ] * a[ i ];
	}
	len = sqrtf( len );
	if ( len < 0.01f )
		return 0;
	for ( int i = 0; i < 3; i++ )
	{
		a[ i ] /= len;
		d += a[ i ] * u[ i ];
	}
	for ( int i = 0; i < 3; i++ )
	{
		u[ i ] -= a[ i ] * d;
		ul += u[ i ] * u[ i ];
	}
	ul = sqrtf( ul );
	if ( ul < 0.001f )
		return 0;
	for ( int i = 0; i < 3; i++ )
		u[ i ] /= ul;
	if ( side )
		CrossProduct( u, a, n );
	else
		CrossProduct( a, u, n );
	for ( int i = 0; i < 3; i++ )
	{
		f[ i ][ 0 ] = a[ i ];
		f[ i ][ 1 ] = u[ i ];
		f[ i ][ 2 ] = n[ i ];
		f[ i ][ 3 ] = p.m[ w ][ i ][ 3 ] + a[ i ] * len * 0.8f + n[ i ] * len * 0.3f;
	}
	return len;
}

// ------------------------------------------------------------------------------------------------------------
// hand meshes and weapon meshes

// what a mesh hangs from: hand and arm bones only (a wrist alone does not make it a hand), or anything else
static bool RcVhLimbMesh( studiohdr_t *hdr, const mstudiomodel_t *sub, const mstudiomesh_t *mesh, int *pCount )
{
	mstudiobone_t *bones = (mstudiobone_t *)( (byte *)hdr + hdr->boneindex );
	byte *vb = (byte *)hdr + sub->vertinfoindex;
	short *tri = (short *)( (byte *)hdr + mesh->triindex );
	int nHand = 0, nOther = 0, nAll = 0;
	static int rgCount[ MAXSTUDIOBONES ];
	memset( rgCount, 0, sizeof( rgCount ) );
	for ( int i; ( i = *tri++ ) != 0; )
	{
		for ( i = abs( i ); i > 0; i--, tri += 4 )
			rgCount[ vb[ tri[ 0 ] ] & 127 ]++;
	}
	for ( int b = 0; b < hdr->numbones; b++ )
	{
		if ( !rgCount[ b ] )
			continue;
		bool bWrist;
		nAll += rgCount[ b ];
		if ( !RcVhLimb( bones[ b ].name, bWrist ) )
			nOther += rgCount[ b ];
		else if ( !bWrist )
			nHand += rgCount[ b ];
	}
	bool bHand = nHand > 0 && nOther * 50 < nAll;
	for ( int b = 0; b < hdr->numbones && pCount && !bHand; b++ )
		pCount[ b ] += rgCount[ b ];
	return bHand;
}

bool RcVrHands_IsHandMesh( studiohdr_t *hdr, const mstudiomodel_t *sub, const mstudiomesh_t *mesh, const char *texture )
{
	if ( strstr( texture, "glove" ) || strstr( texture, "finger" ) || strstr( texture, "sleeve" ) )
		return true;
	static struct { const mstudiomesh_t *mesh; int length, tri; bool bHand; } rgKnown[ 128 ];
	int i = ( (unsigned)( (size_t)mesh ) >> 4 ) & 127;
	if ( rgKnown[ i ].mesh != mesh || rgKnown[ i ].length != hdr->length || rgKnown[ i ].tri != mesh->triindex )
	{
		rgKnown[ i ].mesh = mesh;
		rgKnown[ i ].length = hdr->length;
		rgKnown[ i ].tri = mesh->triindex;
		rgKnown[ i ].bHand = RcVhLimbMesh( hdr, sub, mesh, NULL );
	}
	return rgKnown[ i ].bHand;
}

// ------------------------------------------------------------------------------------------------------------
// what each hand holds

enum
{
	RCVH_HANDLE,	// by a handle: it stands in the fist as it does on the screen
	RCVH_BARREL,	// a gun: its barrel is the aim, whatever way the hand is
	RCVH_HANG,		// it hangs from the hand (the lantern)
};

static struct RcVhHeld_t
{
	char		name[ 64 ];
	int			length;				// 0: nothing
	int			seq;				// the animation the pose is from
	int			iMain;				// the weapon's own bone, -1 for hands alone
	int			iKind;
	int			iSrc;				// the hand that holds it in its model
	float		flLonger;			// some are too small for their hands
	RcVhPose_t	idle;
	RcMat_t		frame[ 2 ];
	float		palm[ 2 ];
	float		muzzle[ 3 ];		// from the grip, in palms
	bool		bMuzzle;
	float		fingers[ 2 ][ 5 ][ 3 ][ 4 ];
	bool		bFingers[ 2 ];
	float		yaw;				// RCVH_HANG
	int			iParked;			// a loose part that waits off the screen at rest (a shell, the flare's cap), -1 for none
	bool		bGun;				// B640: loaded by hand
	RcVrMagGun_t	gun;
	byte		part[ MAXSTUDIOBONES ];	// 1 the magazine's bones, 2 the slide's
	int			iMagWhere;
	float		drop, pull;
} s_rgHeld[ 2 ];

// B640: the guns with a magazine. The slides' travel is from the game's own reloads (the M16's handle does not move there)
static const RcVrMagGun_t s_rgMagGuns[] =
{
	{ "/v_glock", "mag", "", "slaidlol", 3, 15, 3.9f, true, "glock/glock_magout", "glock/glock_magin", "glock/glock_rackback", "glock/glock_slide", "clip" },
	{ "/v_p345", "p_mag", "", "p_slide", 7, 8, 3.7f, true, "p345/p345_magout", "p345/p345_magin", "", "p345/p345_slide", "p345_clip" },
	{ "/v_vp70", "magazine", "", "slide", 19, 18, 4.0f, false, "vp70/vp70_magout", "vp70/vp70_magin", "", "vp70/vp70_cock", "vp70_clip" },
	{ "/v_tmp", "mag", "", "charginghandle", 14, 30, 4.7f, false, "tmp/tmp_magout", "tmp/tmp_magin", "tmp/tmp_charger_back", "tmp/tmp_charger_forward", "ammo_tmp" },
	{ "/v_m16", "houseofbullets", "", "cockpuller", 9, 20, 6.0f, false, "m16/m16_magout", "m16/m16_magin", "m16/m16_cock1", "m16/m16_cock2", "ammo_m16" },
	{ "/v_famas", "fam_mag", "", "fam_charginghandle", 23, 30, 8.4f, false, "famas/famas_magout", "famas/famas_magin", "", "famas/famas_cock", "ammo_m16" },
	{ "/v_mp5", "bone_mag", "", "bone_bolt", 27, 30, 5.6f, false, "mp5/mp5_magout", "mp5/mp5_magin", "mp5/mp5_charger_back", "mp5/mp5_charger_forward", "ammo_tmp" },
	{ "/v_g43", "mag", "rounds", "bolt", 26, 10, 11.8f, true, "g43/g43_magout", "g43/g43_magin", "", "g43/g43_cock", "ammo_g43" },
};

static bool RcVhIdle( const char *label )
{
	char n[ 32 ];
	int i;
	for ( i = 0; i < 31 && label[ i ]; i++ )
		n[ i ] = label[ i ] >= 'A' && label[ i ] <= 'Z' ? label[ i ] | 0x20 : label[ i ];
	n[ i ] = 0;
	return strstr( n, "idle" ) && !strstr( n, "sprint" ) && !strstr( n, "iron" ) && !strstr( n, "is_idle" ) && !strstr( n, "raise" );
}

// B640: the magazine's and the slide's bones of a gun and where they are, false when the model has no such bones
static bool RcVhMagGun( studiohdr_t *hdr, const char *name, RcVhHeld_t &held )
{
	int i;
	for ( i = 0; i < ARRAYSIZE( s_rgMagGuns ) && !strstr( name, s_rgMagGuns[ i ].name ); i++ )
		;
	if ( i == ARRAYSIZE( s_rgMagGuns ) )
		return false;
	held.gun = s_rgMagGuns[ i ];
	held.iMagWhere = RCVM_IN;
	held.drop = held.pull = 0;
	memset( held.part, 0, sizeof( held.part ) );
	mstudiobone_t *bones = (mstudiobone_t *)( (byte *)hdr + hdr->boneindex );
	bool bMag = false, bSlide = false;
	for ( int b = 0; b < hdr->numbones; b++ )
	{
		if ( !_stricmp( bones[ b ].name, held.gun.mag ) || !_stricmp( bones[ b ].name, held.gun.mag2 ) )
			held.part[ b ] = 1, bMag = true;
		else if ( !_stricmp( bones[ b ].name, held.gun.slide ) )
			held.part[ b ] = 2, bSlide = true;
		else if ( bones[ b ].parent >= 0 )
			held.part[ b ] = held.part[ bones[ b ].parent ];
	}
	if ( !bMag || !bSlide || held.part[ held.iMain ] )
		return false;

	// their boxes
	const RcMat_t &f = held.frame[ held.iSrc ];
	float cm = 9.7f / held.palm[ held.iSrc ];
	RcVrMagGun_t &g = held.gun;
	for ( int k = 0; k < 3; k++ )
	{
		g.magLo[ k ] = g.slideLo[ k ] = 1e6f;
		g.magHi[ k ] = g.slideHi[ k ] = -1e6f;
	}
	mstudiobodyparts_t *parts = (mstudiobodyparts_t *)( (byte *)hdr + hdr->bodypartindex );
	for ( int p = 0; p < hdr->numbodyparts; p++ )
	{
		mstudiomodel_t *sub = (mstudiomodel_t *)( (byte *)hdr + parts[ p ].modelindex );	// the first of each: the others are lights
		byte *vb = (byte *)hdr + sub->vertinfoindex;
		vec3_t *v = (vec3_t *)( (byte *)hdr + sub->vertindex );
		for ( int n = 0; n < sub->numverts; n++ )
		{
			int part = vb[ n ] < hdr->numbones ? held.part[ vb[ n ] ] : 0;
			if ( !part )
				continue;
			float at[ 3 ];
			RcVhPoint( held.idle.m[ vb[ n ] ], v[ n ], at );
			for ( int k = 0; k < 3; k++ )
			{
				float x = ( at[ k ] - f[ k ][ 3 ] ) * cm, *lo = part == 1 ? g.magLo : g.slideLo, *hi = part == 1 ? g.magHi : g.slideHi;
				if ( x < lo[ k ] ) lo[ k ] = x;
				if ( x > hi[ k ] ) hi[ k ] = x;
			}
		}
	}
	if ( g.magLo[ 0 ] > g.magHi[ 0 ] || g.slideLo[ 0 ] > g.slideHi[ 0 ] )
		return false;
	g.hold[ 0 ] = ( g.magLo[ 0 ] + g.magHi[ 0 ] ) / 2;
	g.hold[ 1 ] = ( g.magLo[ 1 ] + g.magHi[ 1 ] ) / 2;
	g.hold[ 2 ] = g.magLo[ 2 ] + ( g.magHi[ 2 ] - g.magLo[ 2 ] ) * 0.3f;
	return true;
}

void RcVrHands_Held( int h, studiohdr_t *hdr, const char *name, int seq )
{
	RcVhHeld_t &held = s_rgHeld[ h ];
	if ( !hdr || !name || hdr->numbones <= 0 || hdr->numbones > MAXSTUDIOBONES )
	{
		held.length = 0;
		held.name[ 0 ] = 0;
		return;
	}
	mstudioseqdesc_t *desc = (mstudioseqdesc_t *)( (byte *)hdr + hdr->seqindex );
	bool bIdle = seq >= 0 && seq < hdr->numseq && RcVhIdle( desc[ seq ].label );
	bool bSame = held.length == hdr->length && !strncmp( held.name, name, sizeof( held.name ) - 1 );
	if ( bSame && ( !bIdle || seq == held.seq ) )
		return;	// the hands keep the pose of the last time the weapon was at rest: a shot or a reload does not move them

	if ( !bIdle )
	{
		for ( seq = 0; seq < hdr->numseq && !RcVhIdle( desc[ seq ].label ); seq++ )
			;
		if ( seq >= hdr->numseq )
			seq = 0;
	}
	held.seq = seq;
	RcVhEval( hdr, seq, 0, held.idle );
	for ( int s = 0; s < 2; s++ )
		held.palm[ s ] = RcVhFrame( hdr, held.idle, s, held.frame[ s ] );

	mstudiobone_t *bones = (mstudiobone_t *)( (byte *)hdr + hdr->boneindex );
	memset( held.bFingers, 0, sizeof( held.bFingers ) );
	for ( int b = 0; b < hdr->numbones; b++ )
	{
		int s, f, j;
		if ( RcVhFinger( bones[ b ].name, s, f, j ) )
		{
			memcpy( held.fingers[ s ][ f ][ j ], held.idle.q[ b ], sizeof( held.idle.q[ b ] ) );
			held.bFingers[ s ] = true;
		}
	}
	if ( bSame )
		return;

	strncpy( held.name, name, sizeof( held.name ) - 1 );
	held.name[ sizeof( held.name ) - 1 ] = 0;
	held.length = hdr->length;
	held.yaw = 0;

	// the bone that carries the weapon: the one most of it hangs from, or the first over it that is not a hand's
	static int rgCount[ MAXSTUDIOBONES ];
	memset( rgCount, 0, sizeof( rgCount ) );
	mstudiobodyparts_t *parts = (mstudiobodyparts_t *)( (byte *)hdr + hdr->bodypartindex );
	for ( int i = 0; i < hdr->numbodyparts; i++ )
	{
		mstudiomodel_t *sub = (mstudiomodel_t *)( (byte *)hdr + parts[ i ].modelindex );
		for ( int k = 0; k < parts[ i ].nummodels; k++ )
		{
			mstudiomesh_t *mesh = (mstudiomesh_t *)( (byte *)hdr + sub[ k ].meshindex );
			for ( int j = 0; j < sub[ k ].nummesh; j++ )
				RcVhLimbMesh( hdr, &sub[ k ], &mesh[ j ], rgCount );
		}
	}
	held.iMain = -1;
	for ( int b = 0; b < hdr->numbones; b++ )
	{
		if ( rgCount[ b ] > 0 && ( held.iMain < 0 || rgCount[ b ] > rgCount[ held.iMain ] ) )
			held.iMain = b;
	}
	bool bWrist;
	while ( held.iMain >= 0 && !RcVhLimb( bones[ held.iMain ].name, bWrist ) && bones[ held.iMain ].parent >= 0 &&
		!( ( bones[ bones[ held.iMain ].parent ].name[ 0 ] | 0x20 ) == 'r' && bones[ bones[ held.iMain ].parent ].name[ 1 ] == '_' ) &&
		!( ( bones[ bones[ held.iMain ].parent ].name[ 0 ] | 0x20 ) == 'l' && bones[ bones[ held.iMain ].parent ].name[ 1 ] == '_' ) )
		held.iMain = bones[ held.iMain ].parent;

	// B631: made small for their hands (a 39 cm fire axe, a 38 cm sledgehammer, a 74 cm shotgun): longer, though not
	// to a real one's full size, as the handle gets thicker with it
	static const struct { const char *name; float k; } rgLonger[] =
		{ { "/v_axe", 1.6f }, { "sledgehammer.mdl", 1.7f }, { "pickaxe", 1.7f }, { "/v_shotgun", 1.25f } };
	held.flLonger = 1;
	for ( int i = 0; i < ARRAYSIZE( rgLonger ); i++ )
	{
		if ( strstr( name, rgLonger[ i ].name ) )
			held.flLonger = rgLonger[ i ].k;
	}
	held.iParked = -1;
	for ( int b = 0; b < hdr->numbones; b++ )
	{
		if ( ( strstr( name, "/v_shotgun" ) && !_stricmp( bones[ b ].name, "lolshel" ) ) || ( strstr( name, "/v_flare" ) && !_stricmp( bones[ b ].name, "object01" ) ) )
			held.iParked = b;
	}
	held.iSrc = strstr( name, "/v_flare" ) ? 0 : 1;	// the flare is in Simon's left hand
	if ( held.palm[ held.iSrc ] <= 0 && held.palm[ !held.iSrc ] > 0 )
		held.iSrc = !held.iSrc;

	// a gun: its muzzle is well in front of the grip, straight ahead
	held.iKind = strstr( name, "/v_camera" ) ? RCVH_BARREL : strstr( name, "/v_lantern" ) ? RCVH_HANG : RCVH_HANDLE;
	held.bMuzzle = false;
	if ( held.iKind == RCVH_HANDLE && held.palm[ held.iSrc ] > 0 && hdr->numattachments > 0 )
	{
		mstudioattachment_t *att = (mstudioattachment_t *)( (byte *)hdr + hdr->attachmentindex );
		float p[ 3 ], cm = 9.7f / held.palm[ held.iSrc ];
		RcVhPoint( held.idle.m[ att[ 0 ].bone ], att[ 0 ].org, p );
		for ( int i = 0; i < 3; i++ )
			p[ i ] -= held.frame[ held.iSrc ][ i ][ 3 ];
		if ( p[ 0 ] * cm > 9 && fabsf( p[ 1 ] * cm ) < 5 && fabsf( p[ 2 ] * cm ) < 16 )
		{
			held.iKind = RCVH_BARREL;
			held.bMuzzle = true;
			for ( int i = 0; i < 3; i++ )
				held.muzzle[ i ] = p[ i ] / held.palm[ held.iSrc ] * held.flLonger;
		}
	}
	held.bGun = held.iKind == RCVH_BARREL && held.iMain >= 0 && RcVhMagGun( hdr, name, held );
}

bool RcVrHands_Holds( int h )
{
	const RcVhHeld_t &held = s_rgHeld[ h ];
	return held.length > 0 && held.iMain >= 0 && held.palm[ held.iSrc ] > 0;
}

bool RcVrHands_HasHands( int h )
{
	return s_rgHeld[ h ].length > 0 && ( s_rgHeld[ h ].palm[ 0 ] > 0 || s_rgHeld[ h ].palm[ 1 ] > 0 );
}

bool RcVrHands_ByHandle( int h )
{
	return RcVrHands_Holds( h ) && s_rgHeld[ h ].iKind == RCVH_HANDLE;
}

bool RcVrHands_Muzzle( int h, float palm, float &left, float &up )
{
	if ( !RcVrHands_Holds( h ) || !s_rgHeld[ h ].bMuzzle )
		return false;
	left = s_rgHeld[ h ].muzzle[ 1 ] * palm;
	up = s_rgHeld[ h ].muzzle[ 2 ] * palm;
	return true;
}

const RcVrMagGun_t *RcVrHands_MagGun( int h )
{
	return RcVrHands_Holds( h ) && s_rgHeld[ h ].bGun ? &s_rgHeld[ h ].gun : NULL;
}

void RcVrHands_Mag( int h, int iWhere, float drop, float pull )
{
	s_rgHeld[ h ].iMagWhere = iWhere;
	s_rgHeld[ h ].drop = drop;
	s_rgHeld[ h ].pull = pull;
}

void RcVrHands_InGun( int h, const RcVrHandPose_t &pose, float palm, const float *point, float *cm )
{
	float k = 9.7f / ( palm * s_rgHeld[ h ].flLonger ), f = 0, r = 0, u = 0;
	for ( int i = 0; i < 3; i++ )
	{
		float d = point[ i ] - pose.pos[ i ];
		f += d * pose.fwd[ i ];
		r += d * pose.right[ i ];
		u += d * pose.up[ i ];
	}
	cm[ 0 ] = f * k;
	cm[ 1 ] = -r * k;
	cm[ 2 ] = u * k;
}

void RcVrHands_FromGun( int h, const RcVrHandPose_t &pose, float palm, const float *cm, float *point )
{
	float k = palm * s_rgHeld[ h ].flLonger / 9.7f;
	for ( int i = 0; i < 3; i++ )
		point[ i ] = pose.pos[ i ] + ( pose.fwd[ i ] * cm[ 0 ] - pose.right[ i ] * cm[ 1 ] + pose.up[ i ] * cm[ 2 ] ) * k;
}

// the controller's axes as a matrix: forward, left, up
static void RcVhAxes( const RcVrHandPose_t &pose, RcMat_t c )
{
	for ( int i = 0; i < 3; i++ )
	{
		c[ i ][ 0 ] = pose.fwd[ i ];
		c[ i ][ 1 ] = -pose.right[ i ];
		c[ i ][ 2 ] = pose.up[ i ];
		c[ i ][ 3 ] = 0;
	}
}

// a hand's frame round the controller's handle, whose top is deg degrees over the aim: the palm faces inwards
static void RcVhHandle( int side, float deg, RcMat_t f )
{
	float a = deg * 3.14159265f / 180, c = cosf( a ), s = sinf( a );
	memset( f, 0, sizeof( RcMat_t ) );
	f[ 0 ][ 0 ] = s;	f[ 0 ][ 1 ] = c;
	f[ 2 ][ 0 ] = -c;	f[ 2 ][ 1 ] = s;
	f[ 1 ][ 2 ] = side ? 1.0f : -1.0f;
}

// how the thing in a hand is turned, in the game
static void RcVhItemRot( int h, const RcVrHandPose_t &pose, RcMat_t rot )
{
	RcVhHeld_t &held = s_rgHeld[ h ];
	const RcMat_t &f = held.frame[ held.iSrc ];
	RcMat_t axes, t, u;
	RcVhAxes( pose, axes );
	if ( held.iKind == RCVH_BARREL )
	{
		memcpy( rot, axes, sizeof( axes ) );
		return;
	}
	if ( held.iKind == RCVH_HANDLE )
	{
		RcVhHandle( held.iSrc, pose.handle, t );
		RcVhRot( t, f, true, u );
		RcVhRot( axes, u, false, rot );
		return;
	}
	// hanging: upright, its handle along the fist (across the palm)
	float side = h ? 1.0f : -1.0f, src = held.iSrc ? 1.0f : -1.0f;
	float nx = axes[ 0 ][ 1 ] * side, ny = axes[ 1 ][ 1 ] * side;	// out of the palm (RcVhHandle)
	if ( nx * nx + ny * ny > 0.04f )
		held.yaw = atan2f( -nx * side, ny * side ) - atan2f( -f[ 0 ][ 2 ] * src, f[ 1 ][ 2 ] * src );
	float c = cosf( held.yaw ), s = sinf( held.yaw );
	memset( rot, 0, sizeof( RcMat_t ) );
	rot[ 0 ][ 0 ] = c;	rot[ 0 ][ 1 ] = -s;
	rot[ 1 ][ 0 ] = s;	rot[ 1 ][ 1 ] = c;
	rot[ 2 ][ 2 ] = 1;
}

// every bone taken through world; light gets the same without the scale, as its light vectors go through the bones
static void RcVhApply( const RcMat_t world, float s, const float in[ 3 ][ 4 ], float bone[ 3 ][ 4 ], float ( *light )[ 4 ] )
{
	RcMat_t out;
	ConcatTransforms( (float ( * )[ 4 ])world, (float ( * )[ 4 ])in, out );
	memcpy( bone, out, sizeof( out ) );
	if ( !light )
		return;
	for ( int i = 0; i < 3; i++ )
	{
		for ( int j = 0; j < 3; j++ )
			light[ i ][ j ] = out[ i ][ j ] / s;
		light[ i ][ 3 ] = out[ i ][ 3 ];
	}
}

bool RcVrHands_ItemBones( int h, studiohdr_t *hdr, RcVrBones_t *bones, RcVrBones_t *light, const RcVrHandPose_t *pose, float palm, float &scale )
{
	RcVhHeld_t &held = s_rgHeld[ h ];
	if ( !RcVrHands_Holds( h ) || hdr->length != held.length || !pose[ h ].valid )
		return false;
	float s = palm / held.palm[ held.iSrc ] * held.flLonger;
	const RcMat_t &f = held.frame[ held.iSrc ];
	float c[ 3 ] = { f[ 0 ][ 3 ], f[ 1 ][ 3 ], f[ 2 ][ 3 ] };
	RcMat_t rot, place, inv, a, world;
	RcVhItemRot( h, pose[ h ], rot );
	RcVhPlace( rot, s, c, pose[ h ].pos, place );

	// the weapon's own bone held where it is at rest, the others where the animation has them round it
	RcVhInverse( ( *bones )[ held.iMain ], inv );
	ConcatTransforms( held.idle.m[ held.iMain ], inv, a );
	ConcatTransforms( place, a, world );
	for ( int b = 0; b < hdr->numbones; b++ )
	{
		RcMat_t in;
		memcpy( in, ( *bones )[ b ], sizeof( in ) );
		RcVhApply( world, s, in, ( *bones )[ b ], light ? ( *light )[ b ] : NULL );
		if ( !held.bGun || !held.part[ b ] )
			continue;

		// B640: the magazine and the slide where the hands have them; at rest in the gun as the model's idle has them
		if ( held.part[ b ] == 1 )
		{
			RcMat_t mag;
			memcpy( mag, place, sizeof( mag ) );
			if ( held.iMagWhere == RCVM_HAND && pose[ !h ].valid )
			{
				// the way the gun would be in that hand, with the hand where the magazine is held
				RcMat_t axes;
				float at[ 3 ], cm = held.palm[ held.iSrc ] / 9.7f;
				for ( int i = 0; i < 3; i++ )
					at[ i ] = c[ i ] + held.gun.hold[ i ] * cm;
				RcVhAxes( pose[ !h ], axes );
				RcVhPlace( axes, s, at, pose[ !h ].pos, mag );
			}
			RcVhApply( mag, s, held.idle.m[ b ], ( *bones )[ b ], light ? ( *light )[ b ] : NULL );
		}
		float back = held.part[ b ] == 2 ? -held.pull : 0, down = held.part[ b ] == 1 && held.iMagWhere == RCVM_IN ? -held.drop : 0;
		for ( int i = 0; i < 3; i++ )
		{
			float move = ( rot[ i ][ 0 ] * back + rot[ i ][ 2 ] * down ) * s * held.palm[ held.iSrc ] / 9.7f;
			( *bones )[ b ][ i ][ 3 ] += move;
			if ( light )
				( *light )[ b ][ i ][ 3 ] += move;
			if ( held.part[ b ] == 1 && held.iMagWhere == RCVM_GONE )
				( *bones )[ b ][ i ][ 0 ] = ( *bones )[ b ][ i ][ 1 ] = ( *bones )[ b ][ i ][ 2 ] = 0;
		}
	}

	// a loose part shows only once the animation brings it to the weapon
	if ( held.iParked >= 0 )
	{
		float ( *part )[ 4 ] = ( *bones )[ held.iParked ];
		float now = 0, rest = 0;
		for ( int i = 0; i < 3; i++ )
		{
			float d = ( part[ i ][ 3 ] - pose[ h ].pos[ i ] ) / s, r = held.idle.m[ held.iParked ][ i ][ 3 ] - c[ i ];
			now += d * d;
			rest += r * r;
		}
		for ( int i = 0; i < 3 && now > rest * 0.6f; i++ )
			part[ i ][ 0 ] = part[ i ][ 1 ] = part[ i ][ 2 ] = 0;
	}
	scale = s;
	return true;
}

// ------------------------------------------------------------------------------------------------------------
// the hands

static struct
{
	char		name[ 64 ];
	int			length;
	RcVhPose_t	rest;
	RcVhPose_t	open, fist[ 2 ];	// swimming has both hands flat; each hand has its fist in another animation
	RcMat_t		frame[ 2 ];
	float		palm[ 2 ];
} s_Hands;

void RcVrHands_Model( studiohdr_t *hdr, const char *name )
{
	if ( !hdr || ( s_Hands.length == hdr->length && !strcmp( s_Hands.name, name ) ) || hdr->numbones > MAXSTUDIOBONES )
		return;
	s_Hands.length = hdr->length;
	strncpy( s_Hands.name, name, sizeof( s_Hands.name ) - 1 );
	int seq = RcVhSequence( hdr, "emptyidle" );
	RcVhEval( hdr, seq < 0 ? 0 : seq, 0, s_Hands.rest );
	s_Hands.open = s_Hands.fist[ 0 ] = s_Hands.fist[ 1 ] = s_Hands.rest;
	if ( ( seq = RcVhSequence( hdr, "swim" ) ) >= 0 )
		RcVhEval( hdr, seq, 0, s_Hands.open );
	if ( ( seq = RcVhSequence( hdr, "sprintempty_idle" ) ) >= 0 )
		RcVhEval( hdr, seq, 10, s_Hands.fist[ 0 ] );
	if ( ( seq = RcVhSequence( hdr, "punch2_miss" ) ) >= 0 )
		RcVhEval( hdr, seq, 10, s_Hands.fist[ 1 ] );
	for ( int s = 0; s < 2; s++ )
		s_Hands.palm[ s ] = RcVhFrame( hdr, s_Hands.rest, s, s_Hands.frame[ s ] );
}

bool RcVrHands_HandBones( int h, studiohdr_t *hdr, RcVrBones_t *bones, RcVrBones_t *light, const RcVrHandPose_t *pose, bool bTwoHand, bool bArms, float palm, float &scale )
{
	if ( hdr->length != s_Hands.length || s_Hands.palm[ h ] <= 0 || !pose[ h ].valid )
		return false;

	// where the hand is and how its fingers are
	const float ( *fingers )[ 3 ][ 4 ] = NULL;
	float flIndex = pose[ h ].trigger, flGrip = pose[ h ].grip, flThumb = pose[ h ].thumb;
	float pos[ 3 ] = { pose[ h ].pos[ 0 ], pose[ h ].pos[ 1 ], pose[ h ].pos[ 2 ] };
	RcMat_t axes, f, hand;
	RcVhAxes( pose[ h ], axes );
	RcVhHandle( h, pose[ h ].handle, f );
	RcVhRot( axes, f, false, hand );
	if ( RcVrHands_Holds( h ) )
	{
		const RcVhHeld_t &held = s_rgHeld[ h ];
		if ( held.iKind == RCVH_BARREL )
		{
			// the gun is on the aim, so the hand is where its model has it; the other hand is its mirror picture
			memcpy( f, held.frame[ held.iSrc ], sizeof( f ) );
			if ( held.iSrc != h )
				f[ 1 ][ 0 ] = -f[ 1 ][ 0 ], f[ 1 ][ 1 ] = -f[ 1 ][ 1 ], f[ 1 ][ 2 ] = -f[ 1 ][ 2 ];
			RcVhRot( axes, f, false, hand );
		}
		if ( held.iSrc == h && held.bFingers[ h ] )
			fingers = held.fingers[ h ];
		else
			flIndex = 0.5f + 0.5f * pose[ h ].trigger, flGrip = 0.85f, flThumb = 0.8f;
	}
	else if ( bTwoHand && RcVrHands_Holds( !h ) && s_rgHeld[ !h ].iKind == RCVH_BARREL && s_rgHeld[ !h ].palm[ !s_rgHeld[ !h ].iSrc ] > 0 && pose[ !h ].valid )
	{
		// on the gun of the other hand, where its model has it; B638: the right hand on a gun in the left one is the
		// mirror picture of that, on the gun's other side
		const RcVhHeld_t &held = s_rgHeld[ !h ];
		const RcMat_t &r = held.frame[ held.iSrc ];
		RcMat_t l;
		memcpy( l, held.frame[ !held.iSrc ], sizeof( l ) );
		if ( held.iSrc == h )
		{
			l[ 1 ][ 0 ] = -l[ 1 ][ 0 ], l[ 1 ][ 1 ] = -l[ 1 ][ 1 ], l[ 1 ][ 2 ] = -l[ 1 ][ 2 ];
			l[ 1 ][ 3 ] = 2 * r[ 1 ][ 3 ] - l[ 1 ][ 3 ];
		}
		float c[ 3 ] = { r[ 0 ][ 3 ], r[ 1 ][ 3 ], r[ 2 ][ 3 ] }, p[ 3 ] = { l[ 0 ][ 3 ], l[ 1 ][ 3 ], l[ 2 ][ 3 ] };
		RcMat_t rot, place;
		RcVhItemRot( !h, pose[ !h ], rot );
		RcVhPlace( rot, palm / held.palm[ held.iSrc ] * held.flLonger, c, pose[ !h ].pos, place );
		RcVhPoint( place, p, pos );
		RcVhRot( rot, l, false, hand );
		if ( held.iSrc != h && held.bFingers[ h ] )
			fingers = held.fingers[ h ];
		else
			flIndex = flGrip = 0.7f, flThumb = 0.6f;
	}

	mstudiobone_t *pbones = (mstudiobone_t *)( (byte *)hdr + hdr->boneindex );
	static RcVhPose_t p;
	p = s_Hands.rest;
	for ( int b = 0; b < hdr->numbones; b++ )
	{
		int side, finger, joint;
		if ( !RcVhFinger( pbones[ b ].name, side, finger, joint ) || side != h )
			continue;
		if ( fingers )
			memcpy( p.q[ b ], fingers[ finger ][ joint ], sizeof( p.q[ b ] ) );
		else
		{
			float t = finger == 0 ? flThumb : finger == 1 ? flIndex : flGrip;
			float from[ 4 ], to[ 4 ];
			memcpy( from, s_Hands.open.q[ b ], sizeof( from ) );
			memcpy( to, s_Hands.fist[ h ].q[ b ], sizeof( to ) );
			QuaternionSlerp( from, to, t < 0 ? 0 : t > 1 ? 1 : t, p.q[ b ] );
		}
	}
	RcVhBones( hdr, p );

	float s = palm / s_Hands.palm[ h ];
	const RcMat_t &own = s_Hands.frame[ h ];
	float c[ 3 ] = { own[ 0 ][ 3 ], own[ 1 ][ 3 ], own[ 2 ][ 3 ] };
	RcMat_t rot, world;
	RcVhRot( hand, own, true, rot );
	RcVhPlace( rot, s, c, pos, world );
	int iWrist = RcVhBone( hdr, h ? 'r' : 'l', "wr", "wrist" );
	float w[ 3 ] = { p.m[ iWrist ][ 0 ][ 3 ], p.m[ iWrist ][ 1 ][ 3 ], p.m[ iWrist ][ 2 ][ 3 ] }, wrist[ 3 ];
	RcVhPoint( world, w, wrist );
	for ( int b = 0; b < hdr->numbones; b++ )
	{
		const char *n = pbones[ b ].name;
		if ( ( n[ 0 ] | 0x20 ) == ( h ? 'r' : 'l' ) && n[ 1 ] == '_' && ( bArms || !RcVhArm( n ) ) )
		{
			RcVhApply( world, s, p.m[ b ], ( *bones )[ b ], light ? ( *light )[ b ] : NULL );
			continue;
		}
		// the arm and the other hand, folded into the wrist
		for ( int i = 0; i < 3; i++ )
		{
			for ( int j = 0; j < 4; j++ )
			{
				( *bones )[ b ][ i ][ j ] = j == 3 ? wrist[ i ] : 0;
				if ( light )
					( *light )[ b ][ i ][ j ] = j == 3 ? wrist[ i ] : 0;
			}
		}
	}
	scale = s;
	return true;
}
