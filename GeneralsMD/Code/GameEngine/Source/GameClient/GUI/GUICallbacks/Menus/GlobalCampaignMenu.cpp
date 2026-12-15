/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 TheSuperHackers
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// FILE: GlobalCampaignMenu.cpp ///////////////////////////////////////////////////////////////////
// Desc: The simplest possible turn based global campaign.
//
//  * Europe is split into regions, each owned by USA, China or GLA.
//  * Every faction has army tokens. On its turn a faction may move each token once,
//    to a neighbouring region.
//  * Moving into an own region is free. Moving into an enemy region is an attack:
//    the player fights it as a normal skirmish battle against the AI, the winner keeps
//    the region. Battles between two AI factions are decided by a coin flip.
//  * Attacker wins: region changes owner, the defending tokens there are destroyed and
//    the attacking token moves in. Attacker loses: the attacking token is destroyed.
//  * The player wins by owning every region and loses with no regions or no tokens left.
//
//  The state is saved after every change to GlobalCampaign.ini in the user data folder.
//  The screen is built in code (no .wnd file), see TheWindowLayoutCodeBuilder.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/GlobalData.h"
#include "Common/MessageStream.h"
#include "Common/MultiplayerSettings.h"
#include "Common/NameKeyGenerator.h"
#include "Common/PlayerTemplate.h"
#include "Common/RandomValue.h"
#include "Common/UserPreferences.h"
#include "GameClient/Display.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/GlobalCampaign.h"
#include "GameClient/MapUtil.h"
#include "GameClient/Shell.h"
#include "GameClient/WindowLayout.h"
#include "GameLogic/GameLogic.h"
#include "GameNetwork/GameInfo.h"

#include <vector>
#include <stdlib.h>
#include <time.h>

// ------------------------------------------------------------------------------------------------
// Static campaign data
// ------------------------------------------------------------------------------------------------

enum
{
	FACTION_USA,
	FACTION_CHINA,
	FACTION_GLA,
	FACTION_COUNT
};

static const char *const s_factionTemplate[FACTION_COUNT] = { "FactionAmerica", "FactionChina", "FactionGLA" };
static const WideChar *const s_factionName[FACTION_COUNT] = { L"USA", L"China", L"GLA" };
// Index into the multiplayer color list (Multiplayer.ini): 1 = red, 2 = blue, 3 = green.
static const Int s_factionColorIndex[FACTION_COUNT] = { 2, 1, 3 };

struct RegionDef
{
	const WideChar *name;
	Real x, y;				///< button center, 0..1 of the map area
	Int startOwner;
	Int startArmies;
};

static const RegionDef s_regions[] =
{
	{ L"Britain",      0.14f, 0.22f, FACTION_USA,   0 },	// 0
	{ L"France",       0.24f, 0.48f, FACTION_USA,   1 },	// 1
	{ L"Benelux",      0.33f, 0.31f, FACTION_USA,   0 },	// 2
	{ L"Germany",      0.44f, 0.36f, FACTION_USA,   1 },	// 3
	{ L"Italy",        0.44f, 0.64f, FACTION_USA,   1 },	// 4
	{ L"Scandinavia",  0.50f, 0.08f, FACTION_CHINA, 0 },	// 5
	{ L"Poland",       0.58f, 0.30f, FACTION_CHINA, 1 },	// 6
	{ L"Balkans",      0.60f, 0.60f, FACTION_GLA,   1 },	// 7
	{ L"Russia",       0.84f, 0.18f, FACTION_CHINA, 1 },	// 8
	{ L"Ukraine",      0.78f, 0.42f, FACTION_CHINA, 1 },	// 9
	{ L"Iberia",       0.10f, 0.74f, FACTION_GLA,   0 },	// 10
	{ L"Turkey",       0.84f, 0.70f, FACTION_GLA,   1 },	// 11
	{ L"North Africa", 0.36f, 0.90f, FACTION_GLA,   1 },	// 12
};

enum { REGION_COUNT = ARRAY_SIZE(s_regions) };

static const Int s_borders[][2] =
{
	{ 0, 1 }, { 0, 2 }, { 1, 2 }, { 1, 3 }, { 1, 4 }, { 1, 10 }, { 2, 3 }, { 3, 4 },
	{ 3, 5 }, { 3, 6 }, { 4, 7 }, { 4, 12 }, { 5, 6 }, { 5, 8 }, { 6, 7 }, { 6, 8 },
	{ 6, 9 }, { 7, 9 }, { 7, 11 }, { 8, 9 }, { 9, 11 }, { 10, 12 }, { 11, 12 },
};

enum { BORDER_COUNT = ARRAY_SIZE(s_borders) };

/// Chance in percent that an AI token attacks when it stands next to an enemy region.
static const Int AI_ATTACK_CHANCE = 70;

/// Game speed of campaign battles. The skirmish speed slider goes up to 60 and defaults to 30;
/// campaign battles run at 75% of the maximum.
static const Int CAMPAIGN_BATTLE_FPS = 45;

static const char *const SAVE_FILE_NAME = "GlobalCampaign.ini";

// ------------------------------------------------------------------------------------------------
// Campaign state
// ------------------------------------------------------------------------------------------------

struct Army
{
	Int faction;
	Int region;
	Bool moved;
};

struct CampaignState
{
	Bool active;
	Bool gameOver;
	Bool playerWon;
	Int playerFaction;
	Int turn;
	Int owner[REGION_COUNT];
	std::vector<Army> armies;

	Bool aiTurn;			///< the AI factions are moving
	Int aiIndex;			///< 0 or 1: which of the two AI factions is moving

	Bool battlePending;		///< a battle is waiting for the player to press "To battle!"
	Bool battlePlayerAttacks;
	Int battleArmy;			///< index into armies of the attacking token
	Int battleTarget;		///< region being attacked
};

static CampaignState s_state;
static Bool s_stateLoaded = FALSE;

static Bool s_battleLaunched = FALSE;	///< we started a skirmish and wait for its result
static Bool s_battleResultKnown = FALSE;
static Bool s_battleWon = FALSE;

static Int s_selectedRegion = -1;
static Bool s_choosingFaction = FALSE;

enum { LOG_LINES = 8 };
static std::vector<UnicodeString> s_log;

// ------------------------------------------------------------------------------------------------
// Windows
// ------------------------------------------------------------------------------------------------

static GameWindow *s_parent = nullptr;
static GameWindow *s_regionButton[REGION_COUNT];
static GameWindow *s_titleText = nullptr;
static GameWindow *s_statusText = nullptr;
static GameWindow *s_logText[LOG_LINES];
static GameWindow *s_buttonEndTurn = nullptr;
static GameWindow *s_buttonBattle = nullptr;
static GameWindow *s_buttonCancel = nullptr;
static GameWindow *s_buttonNew = nullptr;
static GameWindow *s_buttonBack = nullptr;
static GameWindow *s_buttonFaction[FACTION_COUNT];

static Int s_mapLeft, s_mapTop, s_mapWidth, s_mapHeight;
static Int s_regionButtonWidth, s_regionButtonHeight;

// ------------------------------------------------------------------------------------------------
// Helpers
// ------------------------------------------------------------------------------------------------

static Int randomInt( Int range )
{
	return range > 0 ? rand() % range : 0;
}

static Bool areNeighbors( Int a, Int b )
{
	for( Int i = 0; i < BORDER_COUNT; ++i )
	{
		if( (s_borders[i][0] == a && s_borders[i][1] == b) || (s_borders[i][0] == b && s_borders[i][1] == a) )
			return TRUE;
	}
	return FALSE;
}

static Int countRegions( Int faction )
{
	Int count = 0;
	for( Int i = 0; i < REGION_COUNT; ++i )
		if( s_state.owner[i] == faction )
			++count;
	return count;
}

static Int countArmies( Int faction, Int region = -1, Bool onlyReady = FALSE )
{
	Int count = 0;
	for( size_t i = 0; i < s_state.armies.size(); ++i )
	{
		const Army &army = s_state.armies[i];
		if( army.faction != faction )
			continue;
		if( region >= 0 && army.region != region )
			continue;
		if( onlyReady && army.moved )
			continue;
		++count;
	}
	return count;
}

static Int findReadyArmy( Int faction, Int region )
{
	for( size_t i = 0; i < s_state.armies.size(); ++i )
	{
		const Army &army = s_state.armies[i];
		if( army.faction == faction && army.region == region && !army.moved )
			return (Int)i;
	}
	return -1;
}

static Int aiFaction( Int aiIndex )
{
	return (s_state.playerFaction + 1 + aiIndex) % FACTION_COUNT;
}

static void addLog( const UnicodeString &line )
{
	s_log.push_back( line );
	while( s_log.size() > LOG_LINES )
		s_log.erase( s_log.begin() );
}

static Int findPlayerTemplateIndex( Int faction )
{
	for( Int i = 0; i < ThePlayerTemplateStore->getPlayerTemplateCount(); ++i )
	{
		const PlayerTemplate *pt = ThePlayerTemplateStore->getNthPlayerTemplate( i );
		if( pt && pt->getName().compareNoCase( s_factionTemplate[faction] ) == 0 )
			return i;
	}
	return PLAYERTEMPLATE_RANDOM;
}

// ------------------------------------------------------------------------------------------------
// Save / load
// ------------------------------------------------------------------------------------------------

static void saveState()
{
	UserPreferences prefs;
	prefs.load( SAVE_FILE_NAME );	// keeps hand made keys, like RegionNMap overrides

	// drop the old tokens, their count may have shrunk
	for( Int i = 0; i < 1000; ++i )
	{
		AsciiString key;
		key.format( "Army%dFaction", i );
		if( prefs.find( key ) == prefs.end() )
			break;
		prefs.erase( key );
		key.format( "Army%dRegion", i );
		prefs.erase( key );
		key.format( "Army%dMoved", i );
		prefs.erase( key );
	}

	prefs.setInt( "Version", 1 );
	prefs.setBool( "Active", s_state.active );
	prefs.setBool( "GameOver", s_state.gameOver );
	prefs.setBool( "PlayerWon", s_state.playerWon );
	prefs.setInt( "PlayerFaction", s_state.playerFaction );
	prefs.setInt( "Turn", s_state.turn );
	prefs.setBool( "AITurn", s_state.aiTurn );
	prefs.setInt( "AIIndex", s_state.aiIndex );
	prefs.setBool( "BattlePending", s_state.battlePending );
	prefs.setBool( "BattlePlayerAttacks", s_state.battlePlayerAttacks );
	prefs.setInt( "BattleArmy", s_state.battleArmy );
	prefs.setInt( "BattleTarget", s_state.battleTarget );

	for( Int r = 0; r < REGION_COUNT; ++r )
	{
		AsciiString key;
		key.format( "Region%dOwner", r );
		prefs.setInt( key, s_state.owner[r] );
	}

	prefs.setInt( "ArmyCount", (Int)s_state.armies.size() );
	for( size_t a = 0; a < s_state.armies.size(); ++a )
	{
		AsciiString key;
		key.format( "Army%dFaction", (Int)a );
		prefs.setInt( key, s_state.armies[a].faction );
		key.format( "Army%dRegion", (Int)a );
		prefs.setInt( key, s_state.armies[a].region );
		key.format( "Army%dMoved", (Int)a );
		prefs.setBool( key, s_state.armies[a].moved );
	}

	prefs.write();
}

static void loadState()
{
	s_state.active = FALSE;

	UserPreferences prefs;
	if( !prefs.load( SAVE_FILE_NAME ) )
		return;

	s_state.active = prefs.getBool( "Active", FALSE );
	s_state.gameOver = prefs.getBool( "GameOver", FALSE );
	s_state.playerWon = prefs.getBool( "PlayerWon", FALSE );
	s_state.playerFaction = prefs.getInt( "PlayerFaction", FACTION_USA );
	s_state.turn = prefs.getInt( "Turn", 1 );
	s_state.aiTurn = prefs.getBool( "AITurn", FALSE );
	s_state.aiIndex = prefs.getInt( "AIIndex", 0 );
	s_state.battlePending = prefs.getBool( "BattlePending", FALSE );
	s_state.battlePlayerAttacks = prefs.getBool( "BattlePlayerAttacks", FALSE );
	s_state.battleArmy = prefs.getInt( "BattleArmy", -1 );
	s_state.battleTarget = prefs.getInt( "BattleTarget", -1 );

	if( s_state.playerFaction < 0 || s_state.playerFaction >= FACTION_COUNT )
		s_state.playerFaction = FACTION_USA;

	for( Int r = 0; r < REGION_COUNT; ++r )
	{
		AsciiString key;
		key.format( "Region%dOwner", r );
		Int owner = prefs.getInt( key, s_regions[r].startOwner );
		if( owner < 0 || owner >= FACTION_COUNT )
			owner = s_regions[r].startOwner;
		s_state.owner[r] = owner;
	}

	s_state.armies.clear();
	Int armyCount = prefs.getInt( "ArmyCount", 0 );
	for( Int i = 0; i < armyCount; ++i )
	{
		Army army;
		AsciiString key;
		key.format( "Army%dFaction", i );
		army.faction = prefs.getInt( key, -1 );
		key.format( "Army%dRegion", i );
		army.region = prefs.getInt( key, -1 );
		key.format( "Army%dMoved", i );
		army.moved = prefs.getBool( key, FALSE );
		if( army.faction < 0 || army.faction >= FACTION_COUNT || army.region < 0 || army.region >= REGION_COUNT )
			continue;
		s_state.armies.push_back( army );
	}

	if( s_state.battlePending )
	{
		const Bool armyOk = s_state.battleArmy >= 0 && s_state.battleArmy < (Int)s_state.armies.size();
		const Bool targetOk = s_state.battleTarget >= 0 && s_state.battleTarget < REGION_COUNT;
		if( !armyOk || !targetOk )
			s_state.battlePending = FALSE;
	}
}

static void startNewCampaign( Int playerFaction )
{
	s_state.active = TRUE;
	s_state.gameOver = FALSE;
	s_state.playerWon = FALSE;
	s_state.playerFaction = playerFaction;
	s_state.turn = 1;
	s_state.aiTurn = FALSE;
	s_state.aiIndex = 0;
	s_state.battlePending = FALSE;
	s_state.battlePlayerAttacks = FALSE;
	s_state.battleArmy = -1;
	s_state.battleTarget = -1;
	s_state.armies.clear();

	for( Int r = 0; r < REGION_COUNT; ++r )
	{
		s_state.owner[r] = s_regions[r].startOwner;
		for( Int a = 0; a < s_regions[r].startArmies; ++a )
		{
			Army army;
			army.faction = s_regions[r].startOwner;
			army.region = r;
			army.moved = FALSE;
			s_state.armies.push_back( army );
		}
	}

	s_selectedRegion = -1;
	s_log.clear();
	UnicodeString line;
	line.format( L"New campaign as %ls. Turn 1, your move.", s_factionName[playerFaction] );
	addLog( line );
	saveState();
}

// ------------------------------------------------------------------------------------------------
// Maps
// ------------------------------------------------------------------------------------------------

/// Returns the map file to fight over a region on. "Region<N>Map = maps\...\x.map" in the ini overrides it.
static AsciiString getMapForRegion( Int region )
{
	TheMapCache->updateCache();

	UserPreferences prefs;
	prefs.load( SAVE_FILE_NAME );
	AsciiString key;
	key.format( "Region%dMap", region );
	AsciiString overrideMap = prefs.getAsciiString( key, AsciiString::TheEmptyString );
	if( overrideMap.isNotEmpty() && TheMapCache->findMap( overrideMap ) )
		return overrideMap;

	std::vector<AsciiString> pool;
	for( MapCache::const_iterator it = TheMapCache->begin(); it != TheMapCache->end(); ++it )
	{
		const MapMetaData &md = it->second;
		if( md.m_isMultiplayer && md.m_isOfficial && md.m_numPlayers == 2 )
			pool.push_back( it->first );
	}
	if( pool.empty() )
	{
		for( MapCache::const_iterator it = TheMapCache->begin(); it != TheMapCache->end(); ++it )
		{
			const MapMetaData &md = it->second;
			if( md.m_isMultiplayer && md.m_numPlayers >= 2 )
				pool.push_back( it->first );
		}
	}
	if( pool.empty() )
		return AsciiString::TheEmptyString;

	return pool[ (region * 7) % pool.size() ];
}

// ------------------------------------------------------------------------------------------------
// Rules
// ------------------------------------------------------------------------------------------------

static void checkGameOver()
{
	if( s_state.gameOver )
		return;

	const Int player = s_state.playerFaction;
	if( countRegions( player ) == REGION_COUNT )
	{
		s_state.gameOver = TRUE;
		s_state.playerWon = TRUE;
		addLog( UnicodeString( L"Europe is yours. VICTORY!" ) );
	}
	else if( countRegions( player ) == 0 || countArmies( player ) == 0 )
	{
		s_state.gameOver = TRUE;
		s_state.playerWon = FALSE;
		addLog( UnicodeString( L"Your armies are gone. DEFEAT." ) );
	}
}

/// Applies the outcome of an attack by token armyIndex on region target.
static void resolveAttack( Int armyIndex, Int target, Bool attackerWon )
{
	const Int attacker = s_state.armies[armyIndex].faction;
	const Int defender = s_state.owner[target];
	const Int origin = s_state.armies[armyIndex].region;

	UnicodeString line;
	if( attackerWon )
	{
		line.format( L"%ls took %ls from %ls.", s_factionName[attacker], s_regions[target].name, s_factionName[defender] );

		// the defending tokens in the region are destroyed; erase from the back so indices stay valid
		for( Int i = (Int)s_state.armies.size() - 1; i >= 0; --i )
		{
			if( s_state.armies[i].region == target && s_state.armies[i].faction == defender )
			{
				s_state.armies.erase( s_state.armies.begin() + i );
				if( i < armyIndex )
					--armyIndex;
			}
		}
		s_state.owner[target] = attacker;
		s_state.armies[armyIndex].region = target;
		s_state.armies[armyIndex].moved = TRUE;

		if( countRegions( defender ) == 0 )
		{
			addLog( line );
			line.format( L"%ls is wiped off the map!", s_factionName[defender] );
		}
	}
	else
	{
		line.format( L"%ls failed to take %ls from %ls.", s_factionName[attacker], s_regions[target].name, s_regions[origin].name );
		s_state.armies.erase( s_state.armies.begin() + armyIndex );
	}
	addLog( line );
	checkGameOver();
}

/// Plays the AI factions until it is the player's turn again or a battle with the player is needed.
static void runAiTurn()
{
	while( s_state.aiTurn && !s_state.gameOver && !s_state.battlePending )
	{
		if( s_state.aiIndex >= FACTION_COUNT - 1 )
		{
			// both AI factions are done
			for( size_t i = 0; i < s_state.armies.size(); ++i )
				s_state.armies[i].moved = FALSE;
			s_state.aiTurn = FALSE;
			s_state.aiIndex = 0;
			++s_state.turn;
			UnicodeString line;
			line.format( L"Turn %d. Your move.", s_state.turn );
			addLog( line );
			break;
		}

		const Int faction = aiFaction( s_state.aiIndex );

		// next token of this faction that has not moved yet
		Int armyIndex = -1;
		for( size_t i = 0; i < s_state.armies.size(); ++i )
		{
			if( s_state.armies[i].faction == faction && !s_state.armies[i].moved )
			{
				armyIndex = (Int)i;
				break;
			}
		}
		if( armyIndex < 0 )
		{
			++s_state.aiIndex;
			continue;
		}

		Army &army = s_state.armies[armyIndex];
		army.moved = TRUE;

		std::vector<Int> enemyNeighbors;
		for( Int r = 0; r < REGION_COUNT; ++r )
			if( s_state.owner[r] != faction && areNeighbors( army.region, r ) )
				enemyNeighbors.push_back( r );

		if( enemyNeighbors.empty() || randomInt( 100 ) >= AI_ATTACK_CHANCE )
			continue;

		const Int target = enemyNeighbors[ randomInt( (Int)enemyNeighbors.size() ) ];
		if( s_state.owner[target] == s_state.playerFaction )
		{
			s_state.battlePending = TRUE;
			s_state.battlePlayerAttacks = FALSE;
			s_state.battleArmy = armyIndex;
			s_state.battleTarget = target;
			UnicodeString line;
			line.format( L"%ls attacks your %ls!", s_factionName[faction], s_regions[target].name );
			addLog( line );
		}
		else
		{
			// AI against AI: coin flip
			resolveAttack( armyIndex, target, randomInt( 2 ) == 0 );
		}
	}
	saveState();
}

// ------------------------------------------------------------------------------------------------
// Battle
// ------------------------------------------------------------------------------------------------

static void launchBattle()
{
	if( !s_state.battlePending )
		return;

	const Int target = s_state.battleTarget;
	const Int enemy = s_state.battlePlayerAttacks ? s_state.owner[target] : s_state.armies[s_state.battleArmy].faction;

	AsciiString mapName = getMapForRegion( target );
	const MapMetaData *md = mapName.isNotEmpty() ? TheMapCache->findMap( mapName ) : nullptr;
	if( md == nullptr )
	{
		addLog( UnicodeString( L"No 2 player skirmish map found, can not fight." ) );
		return;
	}

	if( TheGameLogic->isInGame() )
		TheGameLogic->clearGameData( FALSE );	// stops the shell map

	if( !TheSkirmishGameInfo )
		TheSkirmishGameInfo = NEW SkirmishGameInfo;
	else if( TheSkirmishGameInfo->isInGame() )
		TheSkirmishGameInfo->endGame();

	TheSkirmishGameInfo->init();
	TheSkirmishGameInfo->clearSlotList();
	TheSkirmishGameInfo->reset();
	TheSkirmishGameInfo->setLocalIP( TheSkirmishGameInfo->getSlot( 0 )->getIP() );
	TheSkirmishGameInfo->enterGame();

	GameSlot playerSlot;
	playerSlot.setState( SLOT_PLAYER, UnicodeString( L"Commander" ) );
	playerSlot.setPlayerTemplate( findPlayerTemplateIndex( s_state.playerFaction ) );
	playerSlot.setColor( s_factionColorIndex[s_state.playerFaction] );
	TheSkirmishGameInfo->setSlot( 0, playerSlot );

	GameSlot aiSlot;
	aiSlot.setState( SLOT_MED_AI );
	aiSlot.setPlayerTemplate( findPlayerTemplateIndex( enemy ) );
	aiSlot.setColor( s_factionColorIndex[enemy] );
	TheSkirmishGameInfo->setSlot( 1, aiSlot );

	TheSkirmishGameInfo->setSeed( (Int)time( nullptr ) );
	TheSkirmishGameInfo->setStartingCash( TheMultiplayerSettings->getDefaultStartingMoney() );
	TheSkirmishGameInfo->setSuperweaponRestriction( 0 );
	TheSkirmishGameInfo->setMap( mapName );
	TheSkirmishGameInfo->setMapCRC( md->m_CRC );
	TheSkirmishGameInfo->setMapSize( md->m_filesize );

	s_battleLaunched = TRUE;
	s_battleResultKnown = FALSE;
	s_battleWon = FALSE;
	saveState();

	TheWritableGlobalData->m_mapName = mapName;
	TheSkirmishGameInfo->startGame( 0 );
	InitRandom( TheSkirmishGameInfo->getSeed() );

	GameMessage *msg = TheMessageStream->appendMessage( GameMessage::MSG_NEW_GAME );
	msg->appendIntegerArgument( GAME_SKIRMISH );
	msg->appendIntegerArgument( DIFFICULTY_NORMAL );
	msg->appendIntegerArgument( 0 );
	msg->appendIntegerArgument( CAMPAIGN_BATTLE_FPS );
}

/// Applies the result of a battle we launched. Runs when the campaign screen comes back.
static void finishBattle()
{
	if( !s_battleLaunched )
		return;

	// quitting a battle without a score screen counts as a loss
	const Bool playerWon = s_battleResultKnown && s_battleWon;
	s_battleLaunched = FALSE;
	s_battleResultKnown = FALSE;

	if( !s_state.battlePending )
		return;

	s_state.battlePending = FALSE;
	const Bool attackerWon = s_state.battlePlayerAttacks ? playerWon : !playerWon;
	resolveAttack( s_state.battleArmy, s_state.battleTarget, attackerWon );

	if( s_state.aiTurn )
		runAiTurn();	// the AI was in the middle of its turn
	saveState();
}

void GlobalCampaignOnBattleEnded( Bool localPlayerWon )
{
	if( !s_battleLaunched )
		return;
	s_battleResultKnown = TRUE;
	s_battleWon = localPlayerWon;
}

// ------------------------------------------------------------------------------------------------
// UI
// ------------------------------------------------------------------------------------------------

static Color factionColor( Int faction, Bool bright )
{
	const UnsignedByte boost = bright ? 70 : 0;
	switch( faction )
	{
		case FACTION_USA:   return GameMakeColor( 30 + boost, 60 + boost, 170 + boost / 2, 255 );
		case FACTION_CHINA: return GameMakeColor( 170 + boost / 2, 30 + boost, 30 + boost, 255 );
		default:            return GameMakeColor( 40 + boost, 130 + boost, 40 + boost, 255 );
	}
}

static void regionCenter( Int region, Int *x, Int *y )
{
	*x = s_mapLeft + (Int)(s_regions[region].x * s_mapWidth);
	*y = s_mapTop + (Int)(s_regions[region].y * s_mapHeight);
}

static void refreshUI()
{
	if( s_parent == nullptr )
		return;

	const Bool showMap = s_state.active && !s_choosingFaction;
	const Int player = s_state.playerFaction;

	for( Int r = 0; r < REGION_COUNT; ++r )
	{
		GameWindow *button = s_regionButton[r];
		button->winHide( !showMap );
		if( !showMap )
			continue;

		const Int owner = s_state.owner[r];
		const Int armies = countArmies( owner, r );
		UnicodeString text;
		if( owner == player && countArmies( player, r, TRUE ) > 0 )
			text.format( L"%ls [%d] *", s_regions[r].name, armies );
		else if( armies > 0 )
			text.format( L"%ls [%d]", s_regions[r].name, armies );
		else
			text.format( L"%ls", s_regions[r].name );
		GadgetButtonSetText( button, text );

		const Bool selected = (r == s_selectedRegion);
		const Bool isTarget = s_state.battlePending && r == s_state.battleTarget;
		GadgetButtonSetEnabledColor( button, factionColor( owner, selected ) );
		GadgetButtonSetHiliteColor( button, factionColor( owner, TRUE ) );
		const Color border = (selected || isTarget) ? GameMakeColor( 255, 255, 0, 255 ) : GameMakeColor( 200, 200, 200, 255 );
		GadgetButtonSetEnabledBorderColor( button, border );
		GadgetButtonSetHiliteBorderColor( button, GameMakeColor( 255, 255, 255, 255 ) );
	}

	for( Int f = 0; f < FACTION_COUNT; ++f )
		s_buttonFaction[f]->winHide( showMap );

	UnicodeString title;
	if( showMap )
		title.format( L"GLOBAL CAMPAIGN  -  Turn %d  -  You are %ls", s_state.turn, s_factionName[player] );
	else
		title = UnicodeString( L"GLOBAL CAMPAIGN  -  Choose your faction" );
	GadgetStaticTextSetText( s_titleText, title );

	UnicodeString status;
	if( !showMap )
		status = UnicodeString( L"Pick a side. Your progress is saved to GlobalCampaign.ini after every move." );
	else if( s_state.gameOver )
		status = s_state.playerWon ? UnicodeString( L"VICTORY! Europe is yours. Start a new campaign to play again." )
			: UnicodeString( L"DEFEAT. Start a new campaign to try again." );
	else if( s_state.battlePending )
	{
		const Int target = s_state.battleTarget;
		if( s_state.battlePlayerAttacks )
			status.format( L"Attack %ls (%ls) from %ls? Press To battle! or Cancel.", s_regions[target].name,
				s_factionName[s_state.owner[target]], s_regions[s_state.armies[s_state.battleArmy].region].name );
		else
			status.format( L"%ls attacks your %ls! Press To battle! to defend it.",
				s_factionName[s_state.armies[s_state.battleArmy].faction], s_regions[target].name );
	}
	else if( s_selectedRegion >= 0 )
		status.format( L"Army in %ls selected. Click a neighbouring region to move or attack.", s_regions[s_selectedRegion].name );
	else
		status = UnicodeString( L"Click your region marked * to pick an army. End turn when done." );
	GadgetStaticTextSetText( s_statusText, status );

	for( Int i = 0; i < LOG_LINES; ++i )
	{
		GameWindow *text = s_logText[i];
		text->winHide( !showMap );
		GadgetStaticTextSetText( text, i < (Int)s_log.size() ? s_log[i] : UnicodeString::TheEmptyString );
	}

	const Bool canAct = showMap && !s_state.gameOver;
	s_buttonEndTurn->winHide( !canAct || s_state.battlePending );
	s_buttonBattle->winHide( !canAct || !s_state.battlePending );
	s_buttonCancel->winHide( !canAct || !s_state.battlePending || !s_state.battlePlayerAttacks );
	s_buttonNew->winHide( !showMap );
}

static void onRegionClicked( Int region )
{
	if( s_state.gameOver || s_state.battlePending || s_state.aiTurn )
		return;

	const Int player = s_state.playerFaction;

	if( s_selectedRegion < 0 || region == s_selectedRegion )
	{
		if( region == s_selectedRegion )
			s_selectedRegion = -1;
		else if( s_state.owner[region] == player && findReadyArmy( player, region ) >= 0 )
			s_selectedRegion = region;
		return;
	}

	if( !areNeighbors( s_selectedRegion, region ) )
	{
		// pick another army instead
		s_selectedRegion = (s_state.owner[region] == player && findReadyArmy( player, region ) >= 0) ? region : -1;
		return;
	}

	const Int armyIndex = findReadyArmy( player, s_selectedRegion );
	s_selectedRegion = -1;
	if( armyIndex < 0 )
		return;

	if( s_state.owner[region] == player )
	{
		s_state.armies[armyIndex].region = region;
		s_state.armies[armyIndex].moved = TRUE;
		saveState();
		return;
	}

	s_state.battlePending = TRUE;
	s_state.battlePlayerAttacks = TRUE;
	s_state.battleArmy = armyIndex;
	s_state.battleTarget = region;
	saveState();
}

static void onEndTurn()
{
	if( s_state.gameOver || s_state.battlePending || s_state.aiTurn )
		return;
	s_selectedRegion = -1;
	s_state.aiTurn = TRUE;
	s_state.aiIndex = 0;
	runAiTurn();
}

static void drawCampaignBackground( GameWindow *window, WinInstanceData *instData )
{
	Int width, height;
	window->winGetSize( &width, &height );
	TheDisplay->drawFillRect( 0, 0, width, height, GameMakeColor( 12, 16, 24, 255 ) );
	TheDisplay->drawOpenRect( s_mapLeft, s_mapTop, s_mapWidth, s_mapHeight, 1.0f, GameMakeColor( 70, 80, 100, 255 ) );

	if( !s_state.active || s_choosingFaction )
		return;

	for( Int i = 0; i < BORDER_COUNT; ++i )
	{
		Int x1, y1, x2, y2;
		regionCenter( s_borders[i][0], &x1, &y1 );
		regionCenter( s_borders[i][1], &x2, &y2 );
		TheDisplay->drawLine( x1, y1, x2, y2, 2.0f, GameMakeColor( 120, 120, 140, 255 ) );
	}
}

static WindowMsgHandledType campaignSystem( GameWindow *window, UnsignedInt msg, WindowMsgData mData1, WindowMsgData mData2 )
{
	switch( msg )
	{
		case GWM_CREATE:
			return MSG_HANDLED;

		case GWM_DESTROY:
			s_parent = nullptr;
			return MSG_HANDLED;

		case GWM_INPUT_FOCUS:
			if( mData1 == TRUE )
				*(Bool *)mData2 = TRUE;
			return MSG_HANDLED;

		case GBM_SELECTED:
		{
			GameWindow *control = (GameWindow *)mData1;

			for( Int r = 0; r < REGION_COUNT; ++r )
			{
				if( control == s_regionButton[r] )
				{
					onRegionClicked( r );
					refreshUI();
					return MSG_HANDLED;
				}
			}
			for( Int f = 0; f < FACTION_COUNT; ++f )
			{
				if( control == s_buttonFaction[f] )
				{
					s_choosingFaction = FALSE;
					startNewCampaign( f );
					refreshUI();
					return MSG_HANDLED;
				}
			}

			if( control == s_buttonEndTurn )
				onEndTurn();
			else if( control == s_buttonBattle )
				launchBattle();
			else if( control == s_buttonCancel )
			{
				if( s_state.battlePlayerAttacks )
				{
					s_state.battlePending = FALSE;
					saveState();
				}
			}
			else if( control == s_buttonNew )
				s_choosingFaction = TRUE;
			else if( control == s_buttonBack )
			{
				TheShell->pop();
				return MSG_HANDLED;
			}

			refreshUI();
			return MSG_HANDLED;
		}

		default:
			break;
	}
	return MSG_IGNORED;
}

static void campaignInit( WindowLayout *layout, void *userData )
{
	if( !s_stateLoaded )
	{
		loadState();
		s_stateLoaded = TRUE;
		s_log.clear();
		if( s_state.active )
		{
			UnicodeString line;
			line.format( L"Campaign loaded. Turn %d.", s_state.turn );
			addLog( line );
		}
	}

	finishBattle();

	s_choosingFaction = !s_state.active;
	s_selectedRegion = -1;
	refreshUI();

	layout->hide( FALSE );
	TheWindowManager->winSetFocus( s_parent );
}

static void campaignShutdown( WindowLayout *layout, void *userData )
{
	layout->hide( TRUE );
	TheShell->shutdownComplete( layout );
}

static GameWindow *makeButton( Int x, Int y, Int width, Int height, const WideChar *text )
{
	WinInstanceData instData;
	instData.init();
	BitSet( instData.m_style, GWS_PUSH_BUTTON | GWS_MOUSE_TRACK );
	GameWindow *button = TheWindowManager->gogoGadgetPushButton( s_parent, WIN_STATUS_ENABLED, x, y, width, height, &instData, nullptr, TRUE );
	GadgetButtonSetText( button, UnicodeString( text ) );
	return button;
}

static GameWindow *makeText( Int x, Int y, Int width, Int height, GameFont *font )
{
	WinInstanceData instData;
	instData.init();
	BitSet( instData.m_style, GWS_STATIC_TEXT );
	TextData textData;
	textData.text = nullptr;
	textData.centered = FALSE;
	textData.centeredVertically = TRUE;
	textData.leftMargin = 0;
	textData.topMargin = 0;
	GameWindow *text = TheWindowManager->gogoGadgetStaticText( s_parent, WIN_STATUS_ENABLED | WIN_STATUS_NO_INPUT, x, y, width, height, &instData, &textData, font, TRUE );
	text->winSetEnabledTextColors( GameMakeColor( 230, 230, 230, 255 ), GameMakeColor( 0, 0, 0, 255 ) );
	text->winSetEnabledColor( 0, GameMakeColor( 0, 0, 0, 0 ) );
	text->winSetEnabledBorderColor( 0, GameMakeColor( 0, 0, 0, 0 ) );
	return text;
}

/// Builds the campaign screen when the shell asks for GLOBAL_CAMPAIGN_LAYOUT.
static Bool buildCampaignLayout( WindowLayout *layout, AsciiString filename )
{
	if( filename.compareNoCase( GLOBAL_CAMPAIGN_LAYOUT ) != 0 )
		return FALSE;

	const Int width = (Int)TheDisplay->getWidth();
	const Int height = (Int)TheDisplay->getHeight();

	WinInstanceData instData;
	instData.init();
	BitSet( instData.m_style, GWS_USER_WINDOW );
	s_parent = TheWindowManager->winCreate( nullptr, WIN_STATUS_ENABLED, 0, 0, width, height, campaignSystem, &instData );
	if( s_parent == nullptr )
		return FALSE;
	s_parent->winSetDrawFunc( drawCampaignBackground );
	s_parent->winSetInputFunc( GameWinDefaultInput );
	s_parent->winSetWindowId( TheNameKeyGenerator->nameToKey( "GlobalCampaign.wnd:Parent" ) );

	const Int margin = width / 40;
	const Int panelWidth = width / 4;
	const Int lineHeight = height / 30;

	s_mapLeft = margin;
	s_mapTop = lineHeight * 3;
	s_mapWidth = width - panelWidth - margin * 3;
	s_mapHeight = height - s_mapTop - lineHeight * 4;
	s_regionButtonWidth = width / 8;
	s_regionButtonHeight = lineHeight + lineHeight / 2;

	GameFont *titleFont = TheWindowManager->winFindFont( "Arial", 18, TRUE );
	GameFont *textFont = TheWindowManager->winFindFont( "Arial", 12, FALSE );

	s_titleText = makeText( margin, lineHeight / 2, width - margin * 2, lineHeight, titleFont );
	s_statusText = makeText( margin, lineHeight * 3 / 2, width - margin * 2, lineHeight, textFont );

	const Int panelLeft = width - panelWidth - margin;
	for( Int i = 0; i < LOG_LINES; ++i )
		s_logText[i] = makeText( panelLeft, s_mapTop + i * lineHeight, panelWidth, lineHeight, textFont );

	for( Int r = 0; r < REGION_COUNT; ++r )
	{
		Int x, y;
		regionCenter( r, &x, &y );
		s_regionButton[r] = makeButton( x - s_regionButtonWidth / 2, y - s_regionButtonHeight / 2,
			s_regionButtonWidth, s_regionButtonHeight, s_regions[r].name );
	}

	const Int buttonWidth = width / 7;
	const Int buttonHeight = lineHeight + lineHeight / 3;
	const Int buttonY = height - lineHeight * 2 - buttonHeight / 2;
	s_buttonEndTurn = makeButton( margin, buttonY, buttonWidth, buttonHeight, L"End turn" );
	s_buttonBattle = makeButton( margin, buttonY, buttonWidth, buttonHeight, L"To battle!" );
	s_buttonCancel = makeButton( margin * 2 + buttonWidth, buttonY, buttonWidth, buttonHeight, L"Cancel" );
	s_buttonNew = makeButton( width - margin * 2 - buttonWidth * 2, buttonY, buttonWidth, buttonHeight, L"New campaign" );
	s_buttonBack = makeButton( width - margin - buttonWidth, buttonY, buttonWidth, buttonHeight, L"Back" );

	for( Int f = 0; f < FACTION_COUNT; ++f )
	{
		UnicodeString text;
		text.format( L"Play as %ls", s_factionName[f] );
		s_buttonFaction[f] = makeButton( width / 2 - buttonWidth / 2, height / 3 + f * buttonHeight * 2,
			buttonWidth, buttonHeight, text.str() );
		GadgetButtonSetEnabledColor( s_buttonFaction[f], factionColor( f, FALSE ) );
		GadgetButtonSetHiliteColor( s_buttonFaction[f], factionColor( f, TRUE ) );
	}

	layout->addWindow( s_parent );
	layout->setInit( campaignInit );
	layout->setUpdate( nullptr );
	layout->setShutdown( campaignShutdown );
	layout->hide( TRUE );

	return TRUE;
}

void GlobalCampaignOpen()
{
	static Bool seeded = FALSE;
	if( !seeded )
	{
		srand( (unsigned int)time( nullptr ) );
		seeded = TRUE;
	}

	TheWindowLayoutCodeBuilder = buildCampaignLayout;
	TheShell->push( GLOBAL_CAMPAIGN_LAYOUT );
}
