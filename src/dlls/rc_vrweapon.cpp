// ReCoF VR (B639): weapons that leave the hand and come back to it. The VR client (cl_dll rc_vr.cpp) sends
//   rc_vr_weapon drop <hand> <offset 3> <velocity 3> <forward 3> <up 3>	hand 0: the weapon, 1: the second one of a pair
//   rc_vr_weapon put <hand> <n>	B642: into the holster of quick slot n
//   rc_vr_weapon take <n> <hand>	out of it, beside what the other hand has if the two go together
//   rc_vr_weapon pair out|in <hand>	the magazine of one of two pistols
//   rc_vr_weapon grab <entity> <offset 3>								a thing on the floor or a table, by hand
//   rc_vr_weapon mag <out|lost|back|in|own|rack|fix>					B640: the magazine, see RcVrMag
//   rc_vr_weapon mag <open|shut|round|rack|fix|hand 0|hand 1>			B641: round by round, see RcVrRounds
// offset is the hand's from the eye. What may be dropped is the inventory's own rule (CBasePlayer::InventoryDrop); the
// weapon is then the game's own dropped weapon, which flies, bounces and settles flat (CBasePlayerItem::RcToss)

#include "extdll.h"
#include "util.h"
#include "cbase.h"
#include "player.h"
#include "monsters.h"
#include "weapons.h"
#include "gamerules.h"
#include "CoF_Dual_Weapon.h"

#include <stdlib.h>
#include <string.h>

#define RC_TOSS_SPEED	700		// units a second: a hard throw is about 400
#define RC_TOSS_TIME	3		// seconds in the air before it comes back to the player's feet
#define RC_TOSS_FAR		768		// farther than this from where it was thrown, or this much under it, it comes back too
#define RC_TOSS_UNDER	160
#define RC_HAND_REACH	90		// from the eye: the floor is 64 under a standing player's

extern bool g_rgbRcVrHand[ 33 ];
extern const char *GetClassnameForId[];
extern int gmsgQSlotUpdate;

CBaseEntity *g_pRcDropped;		// what CBasePlayer::DropPlayerItem put in the world

static unsigned char s_rgQuick[ 33 ][ 32 ];	// the quick slots (bits) a dropped weapon was in, by its id

// where a weapon's world model points as it lies: its barrel's or head's angle from the model's x axis, and which of its
// sides is up (1: the right one, -1: the left)
struct RcLie_t
{
	int		id;
	float	angle;
	int		side;
};

static const RcLie_t s_rgLie[] =
{
	{ 4, 28, 1 }, { 6, 88, 1 }, { 7, 25, 1 }, { 9, -90, -1 }, { 11, 180, 1 }, { 12, -15, 1 }, { 13, 105, 1 }, { 1, -90, 1 },
	{ 16, 55, 1 }, { 18, 103, 1 }, { 19, -45, -1 }, { 23, 33, 1 }, { 26, -97, -1 }, { 27, -92, -1 },
};

// the world model's angles for a weapon held along f with its top towards u
static Vector RcHeldAngles( int id, const Vector &f, const Vector &u )
{
	float a = 0;
	int side = 1;
	for ( int i = 0; i < (int)( sizeof( s_rgLie ) / sizeof( s_rgLie[ 0 ] ) ); i++ )
	{
		if ( s_rgLie[ i ].id == id )
		{
			a = s_rgLie[ i ].angle * ( M_PI / 180 );
			side = s_rgLie[ i ].side;
		}
	}
	// in the model: forward ( ca, sa, 0 ), top side * ( -sa, ca, 0 ); its right is then ( 0, 0, side )
	float ca = cos( a ), sa = sin( a );
	Vector r = CrossProduct( f, u );
	Vector x = f * ca - u * ( side * sa );		// the model's axes in the world
	Vector y = f * sa + u * ( side * ca );
	Vector z = r * side;

	// AngleMatrix the other way round; a studio model's pitch is up for positive angles
	Vector angles;
	float xy = sqrt( x.x * x.x + x.y * x.y );
	angles.x = atan2( x.z, xy ) * ( 180 / M_PI );
	if ( xy > 0.001 )
	{
		angles.y = atan2( x.y, x.x ) * ( 180 / M_PI );
		angles.z = atan2( y.z, z.z ) * ( 180 / M_PI );
	}
	else
	{
		angles.y = atan2( -y.x, y.y ) * ( 180 / M_PI );
		angles.z = 0;
	}
	return angles;
}

static float RcWrap( float a )
{
	a = fmod( a, 360.0f );
	return a > 180 ? a - 360 : a < -180 ? a + 360 : a;
}

// off it goes: from the hand, with the hand's speed; vecHome is where it comes back to
void CBasePlayerItem::RcToss( const Vector &vecFrom, const Vector &vecVelocity, const Vector &vecAngles, const Vector &vecHome )
{
	UTIL_SetOrigin( this, vecFrom );
	pev->angles = vecAngles;
	pev->velocity = vecVelocity;
	pev->flags &= ~FL_ONGROUND;
	pev->movetype = MOVETYPE_BOUNCE;
	pev->solid = SOLID_TRIGGER;
	pev->friction = 0.5;

	// a lit flare has its own think
	if ( FClassnameIs( pev, "weapon_flare" ) && pev->iuser1 == 1 )
	{
		pev->movetype = MOVETYPE_TOSS;
		return;
	}

	float speed = vecVelocity.Length();
	pev->avelocity = Vector( -speed * 1.2 - 40, RANDOM_FLOAT( -0.4, 0.4 ) * speed, RANDOM_FLOAT( -40, 40 ) );
	pev->vuser4 = vecHome;
	pev->air_finished = gpGlobals->time + RC_TOSS_TIME;

	SetUse( &CBasePlayerItem::DefaultUse );		// it can be caught
	m_iCurrCaps = CBaseEntity::ObjectCaps() | FCAP_IMPULSE_USE;
	SetTouch( &CBasePlayerItem::RcTossTouch );
	SetThink( &CBasePlayerItem::RcTossThink );
	SetNextThink( 0.01 );
}

void CBasePlayerItem::RcTossTouch( CBaseEntity *pOther )
{
	if ( !pOther || !pOther->IsBSPModel() )
		return;

	// how hard it hits; the engine turns the speed round after this. Sliding, it meets the floor every frame, softly
	float hit = -DotProduct( pev->velocity, gpGlobals->trace_plane_normal );
	if ( gpGlobals->trace_plane_normal.z > 0.7 )
	{
		float slow = hit > 50 ? 0.7 : 1 - 5 * gpGlobals->frametime;
		pev->velocity = pev->velocity * ( slow > 0 ? slow : 0 );
		pev->avelocity = g_vecZero;		// RcTossThink lays it flat from here
	}
	else
		pev->avelocity = pev->avelocity * -0.6;

	if ( hit > 50 )
	{
		float vol = hit > 350 ? 1 : 0.3 + 0.7 * hit / 350;
		EMIT_SOUND_DYN( ENT( pev ), CHAN_BODY, "weapons/generic_ammo_drop.wav", vol, ATTN_NORM, 0, RANDOM_LONG( 72, 88 ) );
	}
}

void CBasePlayerItem::RcTossThink( void )
{
	if ( m_pPlayer )
	{
		SetThink( NULL );
		return;
	}
	SetNextThink( 0.01 );

	const bool bGround = ( pev->flags & FL_ONGROUND ) != 0;
	const bool bHome = pev->vuser4 != g_vecZero;	// not saved with the game: without it, it stays where it is
	bool bLost = !bGround && pev->air_finished < gpGlobals->time;
	if ( bHome && ( bGround || pev->origin.z < pev->vuser4.z - RC_TOSS_UNDER ) )
	{
		Vector d = pev->origin - pev->vuser4;
		int contents = UTIL_PointContents( pev->origin + Vector( 0, 0, 1 ) );
		bLost = bLost || d.z < -RC_TOSS_UNDER || d.Length2D() > RC_TOSS_FAR || contents == CONTENTS_SOLID || contents == CONTENTS_SKY;
	}
	if ( bLost )
	{
		if ( bHome )
			UTIL_SetOrigin( this, pev->vuser4 );
		pev->velocity = pev->avelocity = g_vecZero;
		pev->angles.x = pev->angles.z = 0;
		pev->movetype = MOVETYPE_TOSS;
		DROP_TO_FLOOR( ENT( pev ) );
		Materialize();
		return;
	}

	// flat, as the game's own lie, once it has met the floor
	bool bFlat = pev->avelocity == g_vecZero;
	if ( bFlat )
	{
		float step = 900 * gpGlobals->frametime;
		float *rg[ 2 ] = { &pev->angles.x, &pev->angles.z };
		for ( int i = 0; i < 2; i++ )
		{
			float a = RcWrap( *rg[ i ] );
			*rg[ i ] = a > step ? a - step : a < -step ? a + step : 0;
			bFlat = bFlat && *rg[ i ] == 0;
		}
	}
	else if ( bGround )
		pev->avelocity = g_vecZero;

	if ( bGround && bFlat )
	{
		pev->velocity = g_vecZero;
		pev->movetype = MOVETYPE_TOSS;
		SetTouch( NULL );
		Materialize();
	}
}

static Vector RcVecArg( int i )
{
	Vector v( atof( CMD_ARGV( i ) ), atof( CMD_ARGV( i + 1 ) ), atof( CMD_ARGV( i + 2 ) ) );
	for ( int k = 0; k < 3; k++ )
	{
		if ( !( v[ k ] > -8192 && v[ k ] < 8192 ) )	// and no NaN
			v[ k ] = 0;
	}
	return v;
}

// the hand's place, no farther than an arm and not through a wall
static Vector RcHandAt( CBasePlayer *pPlayer, Vector vecOffset )
{
	float len = vecOffset.Length();
	if ( len > RC_HAND_REACH )
		vecOffset = vecOffset * ( RC_HAND_REACH / len );
	Vector vecEye = pPlayer->pev->origin + pPlayer->pev->view_ofs;
	TraceResult tr;
	UTIL_TraceLine( vecEye, vecEye + vecOffset, ignore_monsters, pPlayer->edict(), &tr );
	if ( tr.flFraction >= 1.0 )
		return vecEye + vecOffset;
	return tr.vecEndPos + tr.vecPlaneNormal * 2;
}

static int RcInventorySlotOf( CBasePlayer *pPlayer, const char *pszClass )
{
	for ( int i = 1; i <= ( pPlayer->m_bThreeSlots ? 3 : 6 ); i++ )
	{
		const char *psz = STRING( pPlayer->inventorySlot[ i ] );
		if ( strlen( psz ) > 1 && !strcmp( pszClass, pPlayer->GetDescriptionFromItem( "classname", (char *)psz ) ) )
			return i;
	}
	return 0;
}

static char *RcQuickSel( CBasePlayer *pPlayer, int n )
{
	return n == 1 ? pPlayer->m_sQuickSel1 : n == 2 ? pPlayer->m_sQuickSel2 : pPlayer->m_sQuickSel3;
}

// what a hand has: 0 the one with the view model, which of a pair is the right one, 1 the other. Of a single weapon the
// other hand has nothing
static CBasePlayerWeapon *RcVrHeld( CBasePlayer *pPlayer, int hand )
{
	if ( !pPlayer->m_pActiveItem )
		return NULL;
	if ( !FClassnameIs( pPlayer->m_pActiveItem->pev, "weapon_dualweapon" ) )
		return hand ? NULL : (CBasePlayerWeapon *)pPlayer->m_pActiveItem;
	return pPlayer->GetPlayerWeapon( hand ? pPlayer->m_iDualWeaponLeftID : pPlayer->m_iDualWeaponRightID );
}

// of a pair, the other one stays in its hand
static void RcVrKeep( CBasePlayer *pPlayer, CBasePlayerWeapon *pOther )
{
	pPlayer->SwitchWeapon( pOther );
	pPlayer->SetDualWieldWeapon( 0 );
	pPlayer->m_iDualWeaponLeftAmmo = pPlayer->m_iDualWeaponRightAmmo = -2;
}

static void RcVrDrop( CBasePlayer *pPlayer )
{
	if ( CMD_ARGC() < 15 || !pPlayer->m_pActiveItem || pPlayer->b_GoingThroughADoor )
		return;

	const int hand = atoi( CMD_ARGV( 2 ) );
	CBasePlayerWeapon *pWeapon = RcVrHeld( pPlayer, hand ), *pOther = RcVrHeld( pPlayer, !hand );
	const int id = pWeapon ? pWeapon->m_iId : 0;
	if ( id < 1 || id >= 32 || pWeapon->pev->iuser3 || pWeapon->pev->max_health == 2 )
		return;		// those two kinds the game takes away for good when they are dropped

	char szClass[ 64 ];
	strncpy( szClass, STRING( pWeapon->pev->classname ), sizeof( szClass ) - 1 );
	szClass[ sizeof( szClass ) - 1 ] = 0;
	int slot = RcInventorySlotOf( pPlayer, szClass );
	if ( !slot )
		return;

	unsigned char quick = 0;
	for ( int n = 1; n <= 3; n++ )
	{
		if ( !strcmp( RcQuickSel( pPlayer, n ), szClass ) )
			quick |= 1 << n;
	}

	g_pRcDropped = NULL;
	pPlayer->InventoryDrop( slot );
	CBaseEntity *pDropped = g_pRcDropped;
	g_pRcDropped = NULL;
	if ( !pDropped )
		return;		// not here, not now: the game has said so

	s_rgQuick[ pPlayer->entindex() ][ id ] = quick;

	if ( pOther )
		RcVrKeep( pPlayer, pOther );

	Vector vecVelocity = RcVecArg( 6 ), f = RcVecArg( 9 ), u = RcVecArg( 12 );
	float speed = vecVelocity.Length();
	if ( speed > RC_TOSS_SPEED )
		vecVelocity = vecVelocity * ( RC_TOSS_SPEED / speed );
	if ( f.Length() < 0.5 || u.Length() < 0.5 )
		f = Vector( 1, 0, 0 ), u = Vector( 0, 0, 1 );
	f = f.Normalize();
	u = ( u - f * DotProduct( u, f ) ).Normalize();
	( (CBasePlayerItem *)pDropped )->RcToss( RcHandAt( pPlayer, RcVecArg( 3 ) ), vecVelocity + pPlayer->pev->velocity,
		RcHeldAngles( id, f, u ), pPlayer->pev->origin );
}

static void RcVrQuickSet( CBasePlayer *pPlayer, int n, const char *pszClass )
{
	extern int gmsgQSlotClear;
	const int slot = pszClass[ 0 ] ? RcInventorySlotOf( pPlayer, pszClass ) : 0;
	strcpy( RcQuickSel( pPlayer, n ), slot ? pszClass : "" );
	pPlayer->m_iQuickSlotSlot[ n ] = slot;
	MESSAGE_BEGIN( MSG_ONE, slot ? gmsgQSlotUpdate : gmsgQSlotClear, NULL, pPlayer->pev );
		WRITE_BYTE( n );
		WRITE_BYTE( slot );
	MESSAGE_END();
}

// B642: a weapon goes into quick slot n's holster and out of the hand; what was in that one changes places with it
static void RcVrPut( CBasePlayer *pPlayer, int hand, int n )
{
	CBasePlayerWeapon *pWeapon = RcVrHeld( pPlayer, hand ), *pOther = RcVrHeld( pPlayer, !hand );
	if ( !pWeapon || n < 1 || n > 3 )
		return;
	if ( FClassnameIs( pWeapon->pev, "weapon_syringe" ) && pWeapon->m_flNextPrimaryAttack > gpGlobals->time )
		return;		// a syringe in use
	char szClass[ 64 ], szThere[ 128 ];
	strncpy( szClass, STRING( pWeapon->pev->classname ), sizeof( szClass ) - 1 );
	szClass[ sizeof( szClass ) - 1 ] = 0;
	if ( !RcInventorySlotOf( pPlayer, szClass ) )
		return;
	strcpy( szThere, RcQuickSel( pPlayer, n ) );
	if ( strcmp( szThere, szClass ) )
	{
		int was = 0;
		for ( int k = 1; k <= 3; k++ )
		{
			if ( !strcmp( RcQuickSel( pPlayer, k ), szClass ) )
				was = k;
		}
		for ( int k = 1; k <= 3 && !was && szThere[ 0 ]; k++ )
		{
			if ( !RcQuickSel( pPlayer, k )[ 0 ] )
				was = k;
		}
		if ( was )
			RcVrQuickSet( pPlayer, was, szThere );
		RcVrQuickSet( pPlayer, n, szClass );
	}

	if ( pOther )
		RcVrKeep( pPlayer, pOther );
	else
	{
		CBasePlayerItem *pItem = pPlayer->m_pActiveItem;
		if ( pWeapon->m_bIronSights )
			pItem->IronsightsFrom();
		pPlayer->ResetAutoaim();
		pItem->Holster();
		pPlayer->m_pLastItem = pItem;
		pPlayer->m_pActiveItem = NULL;
		pPlayer->pev->viewmodel = 0;
		pPlayer->pev->weaponmodel = 0;
	}
	EMIT_SOUND_DYN( ENT( pPlayer->pev ), CHAN_ITEM, "inventory/inventory_click.wav", 0.6, ATTN_NORM, 0, PITCH_NORM );
}

// B642: a weapon of the inventory comes into a hand: beside what the other one has if the game lets the two go together
static void RcVrInto( CBasePlayer *pPlayer, const char *pszClass, CBasePlayerWeapon *pOther )
{
	int id = 0;
	for ( int i = 1; i <= 27 && !id; i++ )
	{
		if ( GetClassnameForId[ i ] && !strcmp( GetClassnameForId[ i ], pszClass ) )
			id = i;
	}
	if ( id && pOther && pOther->m_iId != id && !RcPoliceMP() && pPlayer->CanBeDualWielded( id ) && pPlayer->CanBeDualWielded( pOther->m_iId ) &&
		!( pPlayer->IsAFlashlight( id ) && pPlayer->IsAFlashlight( pOther->m_iId ) ) )
	{
		if ( ( (CBasePlayerWeapon *)pPlayer->m_pActiveItem )->m_bIronSights )
			pPlayer->m_pActiveItem->IronsightsFrom();
		pPlayer->GiveDualWeapon( pOther->m_iId, id );
	}
	else if ( !pPlayer->m_pActiveItem || !FClassnameIs( pPlayer->m_pActiveItem->pev, pszClass ) )
		pPlayer->SelectItem( pszClass );
}

static void RcVrTake( CBasePlayer *pPlayer )
{
	const int n = atoi( CMD_ARGV( 2 ) ), hand = atoi( CMD_ARGV( 3 ) ) != 0;
	if ( CMD_ARGC() < 4 || n < 1 || n > 3 || !RcQuickSel( pPlayer, n )[ 0 ] )
		return;
	char szClass[ 128 ];
	strcpy( szClass, RcQuickSel( pPlayer, n ) );
	CBasePlayerWeapon *pOwn = RcVrHeld( pPlayer, hand ), *pOther = RcVrHeld( pPlayer, !hand );
	if ( pOwn && FClassnameIs( pOwn->pev, szClass ) )
		RcVrPut( pPlayer, hand, n );	// it is this one's holster
	else if ( pPlayer->HasNamedPlayerItem( szClass ) && !( pOther && FClassnameIs( pOther->pev, szClass ) ) )
		RcVrInto( pPlayer, szClass, pOther );
}

static void RcVrGrab( CBasePlayer *pPlayer )
{
	int index = atoi( CMD_ARGV( 2 ) );
	if ( CMD_ARGC() < 6 || index <= gpGlobals->maxClients || index >= gpGlobals->maxEntities )
		return;
	edict_t *pent = INDEXENT( index );
	if ( !pent || pent->free || !pent->pvPrivateData )
		return;
	CBaseEntity *pItem = CBaseEntity::Instance( pent );
	if ( !pItem || pItem->pev->renderfx != 99 || ( pItem->pev->effects & EF_NODRAW ) || !( pItem->ObjectCaps() & FCAP_IMPULSE_USE ) )
		return;		// 99: every weapon, clip and key that lies in the world

	Vector vecHand = RcHandAt( pPlayer, RcVecArg( 3 ) );
	Vector vecItem = pItem->pev->origin + Vector( 0, 0, 2 );
	if ( ( vecItem - vecHand ).Length() > 44 )
		return;
	TraceResult tr;
	UTIL_TraceLine( vecHand, vecItem, ignore_monsters, pPlayer->edict(), &tr );
	if ( tr.flFraction < 1.0 && ( tr.vecEndPos - vecItem ).Length() > 6 )
		return;

	char szClass[ 64 ];
	strncpy( szClass, STRING( pItem->pev->classname ), sizeof( szClass ) - 1 );
	szClass[ sizeof( szClass ) - 1 ] = 0;
	CBasePlayerWeapon *pOther = RcVrHeld( pPlayer, !atoi( CMD_ARGV( 6 ) ) );

	// B644: the game's rules give a weapon only to who has the use button down (CGameRules::CanHavePlayerItem)
	const int pressed = pPlayer->m_afButtonPressed;
	pPlayer->m_afButtonPressed |= IN_USE;
	pItem->Use( pPlayer, pPlayer, USE_SET, 1 );
	pPlayer->m_afButtonPressed = pressed;

	if ( strncmp( szClass, "weapon_", 7 ) || !pPlayer->HasNamedPlayerItem( szClass ) )
		return;

	// into the hand, and into the quick slots it was in if nothing else has them
	int slot = RcInventorySlotOf( pPlayer, szClass );
	RcVrInto( pPlayer, szClass, pOther );
	for ( int id = 1; slot && id <= 27; id++ )
	{
		if ( !GetClassnameForId[ id ] || strcmp( GetClassnameForId[ id ], szClass ) )
			continue;
		unsigned char &quick = s_rgQuick[ pPlayer->entindex() ][ id ];
		for ( int n = 1; n <= 3; n++ )
		{
			if ( !( quick & ( 1 << n ) ) || RcQuickSel( pPlayer, n )[ 0 ] )
				continue;
			RcVrQuickSet( pPlayer, n, szClass );
		}
		quick = 0;
	}
}

// ------------------------------------------------------------------------------------------------------------
// B640: reloading by hand. The client says what the hands did and the rounds are counted here:
//   out	the magazine leaves the gun. Its rounds go to the reserve, all but the one in the chamber, which can still be fired
//   lost	that magazine fell on the floor, and its rounds with it, as in the game's own reload
//   back	it went back into the backpack: they stay in the reserve
//   in		a new magazine, as full as the reserve can make it;  own: the one that came out
//   rack	the slide: after an empty chamber the rounds are only then in the gun
//   fix	the player reloads with the button again: everything where the game has it
// The reserve always has every round that is not in the gun, so nothing that ends it early (another weapon, a scene, a
// save, death) loses or makes one

int gmsgRcVrMag;	// player.cpp registers it: the weapon's id, m_iRcMag and the reserve

static float s_rgflVrSeen[ 33 ];	// when the player last sent a gun in his hand

static bool s_rgbWorks[ 33 ];		// B641: his hand works the pump and the bolt after each shot

static bool RcHasMagazine( int id )
{
	return id == 3 || id == 7 || id == 9 || id == 14 || id == 19 || id == 23 || id == 26 || id == 27;
}

// B641: the shotgun, the rifle and the revolver
static bool RcByRounds( int id )
{
	return id == 4 || id == 11 || id == 21;
}

static void RcMagFix( CBasePlayerWeapon *pWeapon )
{
	if ( !pWeapon || !pWeapon->m_iRcMag )
		return;
	if ( pWeapon->m_iRcMag == 2 && !pWeapon->m_iClip )
		pWeapon->m_iClip = pWeapon->m_iRcMagRounds;
	pWeapon->m_iRcMag = pWeapon->m_iRcMagRounds = 0;
}

// B641: guns that are loaded round by round. m_iRcMag is 1 with the bolt or the cylinder open and 2 when the pump or the
// bolt has to be worked; until it is 0 the gun does not fire (RcVrMagFrame), and its rounds stay where the game has them
//   open, shut	the bolt or the cylinder
//   round		one goes in from the reserve: into an open one, or into the shotgun at any time
//   rack		the pump, or the bolt back and forward
//   hand		who works them after a shot: the hand (1) or the gun by itself, as in the flat game (0)
static void RcVrRounds( CBasePlayer *pPlayer, CBasePlayerWeapon *pWeapon, const char *psz )
{
	const int id = pWeapon->m_iId;
	int &reserve = pPlayer->m_rgAmmo[ pWeapon->m_iPrimaryAmmoType ];
	int &state = pWeapon->m_iRcMag;

	if ( !strcmp( psz, "hand" ) )
		s_rgbWorks[ pPlayer->entindex() ] = atoi( CMD_ARGV( 3 ) ) != 0;
	else if ( !strcmp( psz, "open" ) && id != 4 && state != 1 )
		state = 1;
	else if ( !strcmp( psz, "round" ) && ( id == 4 || state == 1 ) && pWeapon->m_iClip < pWeapon->iMaxClip() && reserve > 0 )
	{
		if ( id == 4 && !pWeapon->m_iClip && s_rgbWorks[ pPlayer->entindex() ] )
			state = 2;		// the first shell has to be pumped into the barrel
		pWeapon->m_iClip++;
		reserve--;
		pPlayer->TabulateAmmo();
	}
	else if ( ( !strcmp( psz, "shut" ) && state == 1 ) || ( !strcmp( psz, "rack" ) && state == 2 ) || !strcmp( psz, "fix" ) )
	{
		state = 0;
		if ( id == 21 )
		{
			pWeapon->pev->body = pWeapon->m_iClip;
			( (CRevolver *)pWeapon )->SetCylinder();
		}
		else if ( pWeapon->m_flNextPrimaryAttack > gpGlobals->time + 0.15 )
			pWeapon->m_flNextPrimaryAttack = gpGlobals->time + 0.15;	// it was waiting for the animation's own
	}
}

// B641: a shot of the shotgun or the rifle (their PrimaryAttack): true when the hand works the pump or the bolt, and
// throws the empty case out with it (the client)
bool RcVrWorkByHand( CBasePlayerWeapon *pWeapon )
{
	int i = pWeapon->m_pPlayer ? pWeapon->m_pPlayer->entindex() : 0;
	if ( i < 1 || i > 32 || !s_rgbWorks[ i ] || !g_rgbRcVrHand[ i ] )
		return false;
	pWeapon->m_iRcMag = 2;
	return true;
}

static void RcVrMag( CBasePlayer *pPlayer, const char *psz )
{
	CBasePlayerWeapon *pWeapon = (CBasePlayerWeapon *)pPlayer->m_pActiveItem;
	if ( pWeapon && RcByRounds( pWeapon->m_iId ) && pWeapon->m_iPrimaryAmmoType >= 0 )
	{
		RcVrRounds( pPlayer, pWeapon, psz );
		return;
	}
	if ( !strcmp( psz, "hand" ) && pPlayer->entindex() <= 32 )
		s_rgbWorks[ pPlayer->entindex() ] = false;
	if ( !pWeapon || !RcHasMagazine( pWeapon->m_iId ) || pWeapon->m_fInReload || pWeapon->m_iPrimaryAmmoType < 0 )
		return;
	int &reserve = pPlayer->m_rgAmmo[ pWeapon->m_iPrimaryAmmoType ];
	int &clip = pWeapon->m_iClip, &mag = pWeapon->m_iRcMag, &rounds = pWeapon->m_iRcMagRounds;
	const bool bEndless = pWeapon->m_iId == 23;	// the FAMAS never runs out

	if ( !strcmp( psz, "out" ) && mag != 1 )
	{
		if ( !mag )
		{
			int keep = clip > 0 ? 1 : 0;
			rounds = clip > 0 ? clip - keep : 0;
			clip = keep;
		}
		mag = 1;
		if ( !bEndless )
			reserve += rounds;
	}
	else if ( !strcmp( psz, "lost" ) && mag == 1 )
	{
		if ( !bEndless )
			reserve = reserve > rounds ? reserve - rounds : 0;
		rounds = 0;
	}
	else if ( !strcmp( psz, "back" ) && mag == 1 )
		rounds = 0;
	else if ( ( !strcmp( psz, "in" ) || !strcmp( psz, "own" ) ) && mag == 1 )
	{
		int n = pWeapon->iMaxClip() - clip;
		if ( psz[ 0 ] == 'o' && n > rounds )
			n = rounds;
		if ( !bEndless )
		{
			if ( n > reserve )
				n = reserve;
			if ( n <= 0 && psz[ 0 ] == 'i' )
				return;		// there is no other magazine
			reserve -= n;
		}
		if ( clip > 0 )
		{
			clip += n;
			mag = rounds = 0;
		}
		else
		{
			rounds = n;
			mag = n > 0 ? 2 : 0;	// its own empty one: as it was
		}
	}
	else if ( !strcmp( psz, "rack" ) && mag == 2 )
		RcMagFix( pWeapon );
	else if ( !strcmp( psz, "fix" ) )
		RcMagFix( pWeapon );
	else
		return;
	pPlayer->TabulateAmmo();
	pWeapon->m_flTimeWeaponIdle = gpGlobals->time;	// the slide's animation goes with the rounds
}

// B642: two pistols, or one with a light beside it: there is no free hand, and the game loads neither. Its magazine
// falls with its rounds, all but the one in the chamber, and at the hip or the backpack it gets a new one
static void RcVrPairMag( CBasePlayer *pPlayer, const char *psz, int hand )
{
	if ( !pPlayer->m_pActiveItem || !FClassnameIs( pPlayer->m_pActiveItem->pev, "weapon_dualweapon" ) )
		return;
	CBasePlayerWeapon *pGun = RcVrHeld( pPlayer, hand );
	if ( !pGun || ( pGun->m_iId != 3 && pGun->m_iId != 7 && pGun->m_iId != 19 && pGun->m_iId != 21 ) || pGun->m_iPrimaryAmmoType < 0 )
		return;
	int &reserve = pPlayer->m_rgAmmo[ pGun->m_iPrimaryAmmoType ];
	int &rounds = hand ? pPlayer->m_iDualWeaponLeftAmmo : pPlayer->m_iDualWeaponRightAmmo;
	if ( reserve <= 0 || rounds < 0 )
		return;
	if ( !strcmp( psz, "out" ) )
	{
		if ( rounds > 1 && pGun->m_iId != 21 )
			rounds = 1;
	}
	else if ( !strcmp( psz, "in" ) )
	{
		int n = pGun->iMaxClip() - rounds;
		n = n > reserve ? reserve : n < 0 ? 0 : n;
		rounds += n;
		reserve -= n;
		pPlayer->TabulateAmmo();
	}
	CDualWeapon *pDual = (CDualWeapon *)pPlayer->m_pActiveItem;
	pDual->UpdateWeaponAmmo();
	pDual->SetAmmoValues();
	pDual->m_flTimeWeaponIdle = gpGlobals->time;	// the slides go with the rounds
	RcDualFor( pPlayer ).m_flNextIdleTime = gpGlobals->time;
}

// before the active weapon's own frame (CBasePlayer::ItemPostFrame)
void RcVrMagFrame( CBasePlayer *pPlayer )
{
	int i = pPlayer->entindex();
	CBasePlayerWeapon *pWeapon = (CBasePlayerWeapon *)pPlayer->m_pActiveItem;
	if ( i < 1 || i > 32 || !pWeapon )
		return;
	if ( g_rgbRcVrHand[ i ] || s_rgflVrSeen[ i ] > gpGlobals->time )
		s_rgflVrSeen[ i ] = gpGlobals->time;

	const bool bDual = FClassnameIs( pWeapon->pev, "weapon_dualweapon" ) != 0;
	const bool bVr = s_rgflVrSeen[ i ] > 0 && s_rgflVrSeen[ i ] > gpGlobals->time - 60;	// not on a ladder or under water
	if ( bDual )
	{
		RcMagFix( pPlayer->GetPlayerWeapon( pPlayer->m_iDualWeaponLeftID ) );
		RcMagFix( pPlayer->GetPlayerWeapon( pPlayer->m_iDualWeaponRightID ) );
		return;
	}
	const bool bRounds = RcByRounds( pWeapon->m_iId );
	if ( !bVr || ( !RcHasMagazine( pWeapon->m_iId ) && !bRounds ) )
	{
		RcMagFix( pWeapon );	// a save from the headset played without it
		return;
	}
	if ( pWeapon->m_fInReload && pWeapon->m_iRcMag )
	{
		// the game's own reload took over: what waited for the slide goes back first
		if ( pWeapon->m_iRcMag == 2 && pWeapon->m_iId != 23 )
			pPlayer->m_rgAmmo[ pWeapon->m_iPrimaryAmmoType ] += pWeapon->m_iRcMagRounds;
		pWeapon->m_iRcMag = pWeapon->m_iRcMagRounds = 0;
	}

	if ( bRounds )
	{
		// the reload button's own reload, or a pump that works by itself again
		if ( ( pPlayer->pev->button & IN_RELOAD ) || ( pWeapon->m_iRcMag == 2 && !s_rgbWorks[ i ] ) )
			pWeapon->m_iRcMag = 0;
		if ( pWeapon->m_iRcMag && ( pPlayer->m_afButtonPressed & IN_ATTACK ) )
		{
			pPlayer->m_afButtonPressed &= ~IN_ATTACK;
			pWeapon->PlayEmptySound();
		}
	}

	static int s_rgSent[ 33 ];
	static float s_rgflSent[ 33 ];
	int reserve = pWeapon->m_iPrimaryAmmoType >= 0 ? pPlayer->m_rgAmmo[ pWeapon->m_iPrimaryAmmoType ] : 0;
	reserve = pWeapon->m_iId == 23 || reserve > 255 ? 255 : reserve < 0 ? 0 : reserve;
	int state = pWeapon->m_iRcMag | ( s_rgbWorks[ i ] ? 8 : 0 );
	int now = pWeapon->m_iId | state << 8 | reserve << 16;
	if ( now == s_rgSent[ i ] && gpGlobals->time < s_rgflSent[ i ] + 1 && gpGlobals->time >= s_rgflSent[ i ] )
		return;
	s_rgSent[ i ] = now;
	s_rgflSent[ i ] = gpGlobals->time;
	MESSAGE_BEGIN( MSG_ONE, gmsgRcVrMag, NULL, pPlayer->pev );
		WRITE_BYTE( pWeapon->m_iId );
		WRITE_BYTE( state );
		WRITE_BYTE( reserve );
	MESSAGE_END();
}

// true when pcmd is the VR client's command (run or refused)
bool RcVrWeaponCommand( edict_t *pEntity, const char *pcmd )
{
	if ( strcmp( pcmd, "rc_vr_weapon" ) )
		return false;

	CBasePlayer *pPlayer = GetClassPtr( (CBasePlayer *)&pEntity->v );
	int i = pPlayer ? pPlayer->entindex() : 0;
	if ( i < 1 || i > 32 || !g_rgbRcVrHand[ i ] || !pPlayer->IsAlive() || pPlayer->m_bInPhoneCall || pPlayer->IsOnLadder() ||
		( pPlayer->pev->flags & FL_FROZEN ) )
		return true;

	if ( FStrEq( CMD_ARGV( 1 ), "drop" ) )
		RcVrDrop( pPlayer );
	else if ( FStrEq( CMD_ARGV( 1 ), "grab" ) )
		RcVrGrab( pPlayer );
	else if ( FStrEq( CMD_ARGV( 1 ), "put" ) )
		RcVrPut( pPlayer, atoi( CMD_ARGV( 2 ) ) != 0, atoi( CMD_ARGV( 3 ) ) );
	else if ( FStrEq( CMD_ARGV( 1 ), "take" ) )
		RcVrTake( pPlayer );
	else if ( FStrEq( CMD_ARGV( 1 ), "pair" ) )
		RcVrPairMag( pPlayer, CMD_ARGV( 2 ), atoi( CMD_ARGV( 3 ) ) != 0 );
	else if ( FStrEq( CMD_ARGV( 1 ), "mag" ) )
		RcVrMag( pPlayer, CMD_ARGV( 2 ) );
	return true;
}
