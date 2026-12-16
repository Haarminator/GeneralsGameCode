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
// Desc: Turn based global campaign on a map of Europe.
//
//  * Europe is split into provinces, each owned by USA, China, GLA or nobody (decorative).
//  * Every faction has army tokens. On its turn a faction may move each token once,
//    to a neighbouring province.
//  * Moving into an own province is free. Moving into an enemy province is an attack:
//    the player fights it as a normal skirmish battle against the AI, the winner keeps
//    the province. Battles between two AI factions are decided by a coin flip.
//  * Attacker wins: province changes owner, the defending tokens there are destroyed and
//    the attacking token moves in. Attacker loses: the attacking token is destroyed.
//  * The player wins by owning every playable province and loses with no provinces or no
//    tokens left.
//
//  Data files (in the game folder):
//    Data\GlobalCampaign\Provinces.ini       - names, positions and land neighbours
//    Data\GlobalCampaign\ProvinceMap.bin     - one byte per map pixel: province id under it
//    Data\GlobalCampaign\StartConditions.ini - owners, armies, sea links and battle settings
//    Data\GlobalCampaign\ProvinceStats.ini     - population, resources and industry (optional, display only)
//    Data\INI\MappedImages\HandCreated\GlobalCampaignProvinces.ini + Art\Textures\gcprovinces.tga
//                                            - one sprite per province, tinted by owner
//
//  The state is saved after every change to GlobalCampaign.ini in the user data folder.
//  The screen is built in code (no .wnd file), see TheWindowLayoutCodeBuilder.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/FileSystem.h"
#include "Common/GlobalData.h"
#include "Common/MessageStream.h"
#include "Common/MultiplayerSettings.h"
#include "Common/NameKeyGenerator.h"
#include "Common/PlayerTemplate.h"
#include "Common/RandomValue.h"
#include "Common/UserPreferences.h"
#include "Common/file.h"
#include "GameClient/Display.h"
#include "GameClient/DisplayString.h"
#include "GameClient/DisplayStringManager.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/GlobalCampaign.h"
#include "GameClient/Image.h"
#include "GameClient/MapUtil.h"
#include "GameClient/Mouse.h"
#include "GameClient/Shell.h"
#include "GameClient/WindowLayout.h"
#include "GameLogic/GameLogic.h"
#include "GameNetwork/GameInfo.h"

#include <map>
#include <vector>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

// ------------------------------------------------------------------------------------------------
// Factions
// ------------------------------------------------------------------------------------------------

enum
{
	FACTION_NONE = -1,
	FACTION_USA,
	FACTION_CHINA,
	FACTION_GLA,
	FACTION_COUNT
};

static const char *const s_factionTemplate[FACTION_COUNT] = { "FactionAmerica", "FactionChina", "FactionGLA" };
static const char *const s_factionKey[FACTION_COUNT] = { "USA", "China", "GLA" };
static const WideChar *const s_factionName[FACTION_COUNT] = { L"USA", L"China", L"GLA" };
// Index into the multiplayer color list (Multiplayer.ini): 1 = red, 2 = blue, 3 = green.
static const Int s_factionColorIndex[FACTION_COUNT] = { 2, 1, 3 };

static const char *const SAVE_FILE_NAME = "GlobalCampaign.ini";
static const char *const PROVINCES_FILE = "Data\\GlobalCampaign\\Provinces.ini";
static const char *const PROVINCE_MAP_FILE = "Data\\GlobalCampaign\\ProvinceMap.bin";
static const char *const START_FILE = "Data\\GlobalCampaign\\StartConditions.ini";
static const char *const STATS_FILE = "Data\\GlobalCampaign\\ProvinceStats.ini";
static const Int SAVE_VERSION = 2;

// ------------------------------------------------------------------------------------------------
// Map data (loaded from the data files)
// ------------------------------------------------------------------------------------------------

struct ProvinceDef
{
	UnicodeString name;
	Int centerX, centerY;		///< map pixels
	Int left, top;				///< sprite position, map pixels
	std::vector<Int> neighbors;
	const Image *image;
	Int population;			///< people, from ProvinceStats.ini
	Int resources;			///< 1-10
	Int industry;			///< 1-10
};

/// Index = province id. Entry 0 is unused.
static std::vector<ProvinceDef> s_provinces;
static Int s_provinceCount = 0;
static Int s_mapPixelWidth = 0;
static Int s_mapPixelHeight = 0;
static std::vector<UnsignedByte> s_provinceMap;
static std::vector< std::pair<Int, Int> > s_links;	///< sea crossings from StartConditions.ini
static Bool s_dataLoaded = FALSE;
static Bool s_haveStats = FALSE;	///< ProvinceStats.ini was found
static UnicodeString s_dataError;

struct StartConfig
{
	Int aiAttackChance;
	Int battleFPS;
	SlotState aiSlot;
	Int startingCash;
	std::vector<Int> owner;		///< index = province id
	std::vector<Int> armies;
	std::map<Int, AsciiString> maps;
};

static StartConfig s_config;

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
	std::vector<Int> owner;		///< index = province id, FACTION_NONE = decorative
	std::vector<Army> armies;

	Bool aiTurn;			///< the AI factions are moving
	Int aiIndex;			///< 0 or 1: which of the two AI factions is moving

	Bool battlePending;		///< a battle is waiting for the player to press "To battle!"
	Bool battlePlayerAttacks;
	Int battleArmy;			///< index into armies of the attacking token
	Int battleTarget;		///< province being attacked
};

static CampaignState s_state;
static Bool s_stateLoaded = FALSE;

static Bool s_battleLaunched = FALSE;	///< we started a skirmish and wait for its result
static Bool s_battleResultKnown = FALSE;
static Bool s_battleWon = FALSE;

static Int s_selectedRegion = -1;
static Bool s_choosingFaction = FALSE;

enum { LOG_LINES = 10 };
static std::vector<UnicodeString> s_log;

// ------------------------------------------------------------------------------------------------
// Windows
// ------------------------------------------------------------------------------------------------

static GameWindow *s_parent = nullptr;
static GameWindow *s_titleText = nullptr;
static GameWindow *s_statusText = nullptr;
static GameWindow *s_hoverText = nullptr;
static GameWindow *s_logText[LOG_LINES];
enum { STAT_LINES = 5 };
static GameWindow *s_statText[STAT_LINES];	///< the player's totals on the right panel
static GameWindow *s_buttonEndTurn = nullptr;
static GameWindow *s_buttonBattle = nullptr;
static GameWindow *s_buttonCancel = nullptr;
static GameWindow *s_buttonNew = nullptr;
static GameWindow *s_buttonBack = nullptr;
static GameWindow *s_buttonFaction[FACTION_COUNT];

static Int s_areaLeft, s_areaTop, s_areaWidth, s_areaHeight;	///< screen rect reserved for the map
static Real s_mapScale = 1.0f;
static Int s_mapX0 = 0, s_mapY0 = 0;							///< screen position of map pixel 0,0

static std::vector<DisplayString *> s_armyStrings;	///< index = province id
static std::vector<Int> s_armyStringCount;
static GameFont *s_markerFont = nullptr;
static Int s_hoverRegion = -1;

// ------------------------------------------------------------------------------------------------
// Text helpers
// ------------------------------------------------------------------------------------------------

static UnicodeString utf8ToUnicode( const char *s )
{
	UnicodeString out;
	const unsigned char *p = (const unsigned char *)s;
	while( *p )
	{
		UnsignedInt c = *p++;
		if( c >= 0xC0 && c < 0xE0 && (*p & 0xC0) == 0x80 )
		{
			c = ((c & 0x1F) << 6) | (*p++ & 0x3F);
		}
		else if( c >= 0xE0 && c < 0xF0 && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80 )
		{
			c = ((c & 0x0F) << 12) | ((p[0] & 0x3F) << 6) | (p[1] & 0x3F);
			p += 2;
		}
		else if( c >= 0x80 )
		{
			c = '?';
		}
		out.concat( (WideChar)c );
	}
	return out;
}

static void trimInPlace( char *s )
{
	size_t len = strlen( s );
	while( len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r' || s[len - 1] == '\n') )
		s[--len] = 0;
	size_t start = 0;
	while( s[start] == ' ' || s[start] == '\t' )
		++start;
	if( start > 0 )
		memmove( s, s + start, len - start + 1 );
}

/// Reads a text file through the game file system and returns its lines without comments.
static Bool readLines( const char *path, std::vector<AsciiString> &lines )
{
	File *file = TheFileSystem->openFile( path, File::READ | File::BINARY );
	if( file == nullptr )
		return FALSE;
	const Int size = file->size();
	char *buffer = file->readEntireAndClose();
	if( buffer == nullptr )
		return FALSE;

	std::vector<char> line;
	for( Int i = 0; i <= size; ++i )
	{
		const char c = (i < size) ? buffer[i] : '\n';
		if( c != '\n' )
		{
			line.push_back( c );
			continue;
		}
		line.push_back( 0 );
		char *text = &line[0];
		char *comment = strchr( text, ';' );
		if( comment )
			*comment = 0;
		trimInPlace( text );
		if( text[0] )
			lines.push_back( AsciiString( text ) );
		line.clear();
	}
	delete[] buffer;
	return TRUE;
}

/// Splits "Key = Value" and returns FALSE when there is no '='.
static Bool splitKeyValue( const AsciiString &line, AsciiString &key, AsciiString &value )
{
	const char *s = line.str();
	const char *eq = strchr( s, '=' );
	if( eq == nullptr )
		return FALSE;
	char keyBuf[128];
	size_t keyLen = (size_t)(eq - s);
	if( keyLen >= sizeof(keyBuf) )
		keyLen = sizeof(keyBuf) - 1;
	memcpy( keyBuf, s, keyLen );
	keyBuf[keyLen] = 0;
	trimInPlace( keyBuf );
	key = keyBuf;

	std::vector<char> valueBuf( strlen( eq + 1 ) + 1 );
	strcpy( &valueBuf[0], eq + 1 );
	trimInPlace( &valueBuf[0] );
	value = &valueBuf[0];
	return TRUE;
}

static Int parseFaction( const char *s )
{
	for( Int f = 0; f < FACTION_COUNT; ++f )
		if( _stricmp( s, s_factionKey[f] ) == 0 )
			return f;
	return FACTION_NONE;
}

// ------------------------------------------------------------------------------------------------
// Data loading
// ------------------------------------------------------------------------------------------------

static Bool isValidProvince( Int id )
{
	return id >= 1 && id <= s_provinceCount;
}

static void addNeighbor( Int a, Int b )
{
	if( !isValidProvince( a ) || !isValidProvince( b ) || a == b )
		return;
	std::vector<Int> &list = s_provinces[a].neighbors;
	for( size_t i = 0; i < list.size(); ++i )
		if( list[i] == b )
			return;
	list.push_back( b );
}

static Bool loadProvinces()
{
	std::vector<AsciiString> lines;
	if( !readLines( PROVINCES_FILE, lines ) )
		return FALSE;

	s_provinces.clear();
	s_provinces.resize( 1 );
	for( size_t i = 0; i < lines.size(); ++i )
	{
		AsciiString key, value;
		if( !splitKeyValue( lines[i], key, value ) )
			continue;

		if( key.compareNoCase( "MapSize" ) == 0 )
		{
			sscanf( value.str(), "%d %d", &s_mapPixelWidth, &s_mapPixelHeight );
			continue;
		}
		if( key.compareNoCase( "Province" ) != 0 )
			continue;

		// ID | Name | X Y | Left Top | neighbours
		std::vector<char> buf( value.getLength() + 1 );
		strcpy( &buf[0], value.str() );
		char *fields[5] = { nullptr, nullptr, nullptr, nullptr, nullptr };
		Int fieldCount = 0;
		char *cursor = &buf[0];
		while( fieldCount < 5 )
		{
			fields[fieldCount++] = cursor;
			char *bar = strchr( cursor, '|' );
			if( bar == nullptr )
				break;
			*bar = 0;
			cursor = bar + 1;
		}
		if( fieldCount < 4 )
			continue;
		for( Int f = 0; f < fieldCount; ++f )
			trimInPlace( fields[f] );

		const Int id = atoi( fields[0] );
		if( id < 1 || id > 255 )
			continue;
		if( (Int)s_provinces.size() <= id )
			s_provinces.resize( id + 1 );

		ProvinceDef &def = s_provinces[id];
		def.name = utf8ToUnicode( fields[1] );
		def.population = def.resources = def.industry = 0;
		def.centerX = def.centerY = def.left = def.top = 0;
		sscanf( fields[2], "%d %d", &def.centerX, &def.centerY );
		sscanf( fields[3], "%d %d", &def.left, &def.top );
		def.neighbors.clear();
		if( fieldCount >= 5 )
		{
			char *p = fields[4];
			while( *p )
			{
				char *end = nullptr;
				const long n = strtol( p, &end, 10 );
				if( end == p )
					break;
				def.neighbors.push_back( (Int)n );
				p = end;
			}
		}
		AsciiString imageName;
		imageName.format( "GCProv%03d", id );
		def.image = TheMappedImageCollection ? TheMappedImageCollection->findImageByName( imageName ) : nullptr;
	}
	s_provinceCount = (Int)s_provinces.size() - 1;
	return s_provinceCount > 0 && s_mapPixelWidth > 0 && s_mapPixelHeight > 0;
}

static Bool loadProvinceMap()
{
	File *file = TheFileSystem->openFile( PROVINCE_MAP_FILE, File::READ | File::BINARY );
	if( file == nullptr )
		return FALSE;
	const Int size = file->size();
	char *buffer = file->readEntireAndClose();
	if( buffer == nullptr )
		return FALSE;
	const Bool ok = (size == s_mapPixelWidth * s_mapPixelHeight);
	if( ok )
		s_provinceMap.assign( (UnsignedByte *)buffer, (UnsignedByte *)buffer + size );
	delete[] buffer;
	return ok;
}

/// Reads StartConditions.ini. Settings and sea links are used live; owners and armies only by a new campaign.
static void loadStartConditions()
{
	s_config.aiAttackChance = 70;
	s_config.battleFPS = 45;
	s_config.aiSlot = SLOT_MED_AI;
	s_config.startingCash = 0;
	s_config.owner.assign( s_provinceCount + 1, FACTION_NONE );
	s_config.armies.assign( s_provinceCount + 1, 0 );
	s_config.maps.clear();
	s_links.clear();

	std::vector<AsciiString> lines;
	if( !readLines( START_FILE, lines ) )
		return;

	for( size_t i = 0; i < lines.size(); ++i )
	{
		AsciiString key, value;
		if( !splitKeyValue( lines[i], key, value ) )
			continue;
		const char *v = value.str();

		if( key.compareNoCase( "AIAttackChance" ) == 0 )
			s_config.aiAttackChance = atoi( v );
		else if( key.compareNoCase( "BattleFPS" ) == 0 )
			s_config.battleFPS = atoi( v );
		else if( key.compareNoCase( "StartingCash" ) == 0 )
			s_config.startingCash = atoi( v );
		else if( key.compareNoCase( "AIDifficulty" ) == 0 )
		{
			if( _stricmp( v, "Easy" ) == 0 )
				s_config.aiSlot = SLOT_EASY_AI;
			else if( _stricmp( v, "Hard" ) == 0 || _stricmp( v, "Brutal" ) == 0 )
				s_config.aiSlot = SLOT_BRUTAL_AI;
			else
				s_config.aiSlot = SLOT_MED_AI;
		}
		else if( key.compareNoCase( "Link" ) == 0 )
		{
			Int a = 0, b = 0;
			if( sscanf( v, "%d %d", &a, &b ) == 2 && isValidProvince( a ) && isValidProvince( b ) )
				s_links.push_back( std::make_pair( a, b ) );
		}
		else if( key.compareNoCase( "Map" ) == 0 )
		{
			char *end = nullptr;
			const Int id = (Int)strtol( v, &end, 10 );
			if( isValidProvince( id ) && end != v )
			{
				while( *end == ' ' || *end == '\t' )
					++end;
				AsciiString mapName( end );
				mapName.toLower();
				s_config.maps[id] = mapName;
			}
		}
		else if( key.compareNoCase( "Province" ) == 0 )
		{
			Int id = 0, armies = 0;
			char ownerBuf[32] = { 0 };
			if( sscanf( v, "%d %31s %d", &id, ownerBuf, &armies ) >= 2 && isValidProvince( id ) )
			{
				s_config.owner[id] = parseFaction( ownerBuf );
				s_config.armies[id] = (s_config.owner[id] == FACTION_NONE) ? 0 : armies;
			}
		}
	}

	if( s_config.battleFPS < 15 )
		s_config.battleFPS = 15;
	if( s_config.battleFPS > 1000 )
		s_config.battleFPS = 1000;
}

/// Reads ProvinceStats.ini: "Province = ID Population Resources Industry". Optional, display only.
/// Read every time the campaign screen opens, so it can be edited while the game runs.
static void loadProvinceStats()
{
	for( Int id = 1; id <= s_provinceCount; ++id )
	{
		s_provinces[id].population = 0;
		s_provinces[id].resources = 0;
		s_provinces[id].industry = 0;
	}

	std::vector<AsciiString> lines;
	s_haveStats = readLines( STATS_FILE, lines );
	if( !s_haveStats )
		return;

	for( size_t i = 0; i < lines.size(); ++i )
	{
		AsciiString key, value;
		if( !splitKeyValue( lines[i], key, value ) || key.compareNoCase( "Province" ) != 0 )
			continue;
		Int id = 0, population = 0, resources = 0, industry = 0;
		if( sscanf( value.str(), "%d %d %d %d", &id, &population, &resources, &industry ) < 4 )
			continue;
		if( !isValidProvince( id ) )
			continue;
		s_provinces[id].population = std::max( population, 0 );
		s_provinces[id].resources = std::max( resources, 0 );
		s_provinces[id].industry = std::max( industry, 0 );
	}
}

static void loadCampaignData()
{
	s_dataLoaded = TRUE;
	s_dataError.clear();

	if( !loadProvinces() )
	{
		s_dataError = UnicodeString( L"Missing Data\\GlobalCampaign\\Provinces.ini. Copy the campaign data into the game folder." );
		s_provinceCount = 0;
		return;
	}
	if( !loadProvinceMap() )
	{
		s_dataError = UnicodeString( L"Missing or wrong Data\\GlobalCampaign\\ProvinceMap.bin. Copy the campaign data into the game folder." );
		s_provinceCount = 0;
		return;
	}
	loadStartConditions();
	for( size_t i = 0; i < s_links.size(); ++i )
	{
		addNeighbor( s_links[i].first, s_links[i].second );
		addNeighbor( s_links[i].second, s_links[i].first );
	}
}

// ------------------------------------------------------------------------------------------------
// Helpers
// ------------------------------------------------------------------------------------------------

static Int randomInt( Int range )
{
	return range > 0 ? rand() % range : 0;
}

static Bool areNeighbors( Int a, Int b )
{
	if( !isValidProvince( a ) || !isValidProvince( b ) )
		return FALSE;
	const std::vector<Int> &list = s_provinces[a].neighbors;
	for( size_t i = 0; i < list.size(); ++i )
		if( list[i] == b )
			return TRUE;
	return FALSE;
}

static Bool isPlayable( Int region )
{
	return isValidProvince( region ) && s_state.owner[region] != FACTION_NONE;
}

static Int countRegions( Int faction )
{
	Int count = 0;
	for( Int i = 1; i <= s_provinceCount; ++i )
		if( s_state.owner[i] == faction )
			++count;
	return count;
}

static Int countPlayableRegions()
{
	Int count = 0;
	for( Int i = 1; i <= s_provinceCount; ++i )
		if( s_state.owner[i] != FACTION_NONE )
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

static Int countArmiesIn( Int region )
{
	Int count = 0;
	for( size_t i = 0; i < s_state.armies.size(); ++i )
		if( s_state.armies[i].region == region )
			++count;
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

static const WideChar *provinceName( Int region )
{
	return isValidProvince( region ) ? s_provinces[region].name.str() : L"?";
}

static const WideChar *ownerName( Int faction )
{
	return (faction >= 0 && faction < FACTION_COUNT) ? s_factionName[faction] : L"nobody";
}

/// 56000 -> "56k", 1234567 -> "1.2M"
static UnicodeString formatPopulation( Real people )
{
	UnicodeString text;
	if( people >= 1000000.0f )
		text.format( L"%.1fM", people / 1000000.0f );
	else if( people >= 1000.0f )
		text.format( L"%dk", (Int)(people / 1000.0f + 0.5f) );
	else
		text.format( L"%d", (Int)people );
	return text;
}

struct FactionTotals
{
	Int provinces;
	Real population;
	Int resources;
	Int industry;
};

static FactionTotals getFactionTotals( Int faction )
{
	FactionTotals totals;
	totals.provinces = 0;
	totals.population = 0.0f;
	totals.resources = 0;
	totals.industry = 0;
	for( Int id = 1; id <= s_provinceCount; ++id )
	{
		if( s_state.owner[id] != faction )
			continue;
		++totals.provinces;
		totals.population += (Real)s_provinces[id].population;
		totals.resources += s_provinces[id].resources;
		totals.industry += s_provinces[id].industry;
	}
	return totals;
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
	prefs.load( SAVE_FILE_NAME );

	// drop the old tokens, their count may have shrunk
	for( Int i = 0; i < 100000; ++i )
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

	prefs.setInt( "Version", SAVE_VERSION );
	prefs.setInt( "ProvinceCount", s_provinceCount );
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

	for( Int r = 1; r <= s_provinceCount; ++r )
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
	s_state.owner.assign( s_provinceCount + 1, FACTION_NONE );
	s_state.armies.clear();

	UserPreferences prefs;
	if( !prefs.load( SAVE_FILE_NAME ) )
		return;
	if( prefs.getInt( "Version", 0 ) != SAVE_VERSION || prefs.getInt( "ProvinceCount", 0 ) != s_provinceCount )
		return;	// a save of an older map: start over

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

	for( Int r = 1; r <= s_provinceCount; ++r )
	{
		AsciiString key;
		key.format( "Region%dOwner", r );
		Int owner = prefs.getInt( key, FACTION_NONE );
		if( owner < FACTION_NONE || owner >= FACTION_COUNT )
			owner = FACTION_NONE;
		s_state.owner[r] = owner;
	}

	const Int armyCount = prefs.getInt( "ArmyCount", 0 );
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
		if( army.faction < 0 || army.faction >= FACTION_COUNT || !isValidProvince( army.region ) )
			continue;
		s_state.armies.push_back( army );
	}

	if( s_state.battlePending )
	{
		const Bool armyOk = s_state.battleArmy >= 0 && s_state.battleArmy < (Int)s_state.armies.size();
		if( !armyOk || !isPlayable( s_state.battleTarget ) )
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
	s_state.owner.assign( s_provinceCount + 1, FACTION_NONE );
	s_state.armies.clear();

	for( Int r = 1; r <= s_provinceCount; ++r )
	{
		s_state.owner[r] = s_config.owner[r];
		for( Int a = 0; a < s_config.armies[r]; ++a )
		{
			Army army;
			army.faction = s_config.owner[r];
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

/// Returns the map file to fight over a province on. "Map = <id> <path>" in StartConditions.ini overrides it.
static AsciiString getMapForRegion( Int region )
{
	TheMapCache->updateCache();

	std::map<Int, AsciiString>::const_iterator fixed = s_config.maps.find( region );
	if( fixed != s_config.maps.end() && TheMapCache->findMap( fixed->second ) )
		return fixed->second;

	std::vector<AsciiString> pool;
	for( MapCache::const_iterator it = TheMapCache->begin(); it != TheMapCache->end(); ++it )
	{
		const MapMetaData &md = it->second;
		if( md.m_isMultiplayer && md.m_isOfficial && md.m_numPlayers == 2 )
			pool.push_back( it->first );
	}
	if( pool.empty() )
	{
		for( MapCache::const_iterator it2 = TheMapCache->begin(); it2 != TheMapCache->end(); ++it2 )
		{
			const MapMetaData &md = it2->second;
			if( md.m_isMultiplayer && md.m_numPlayers >= 2 )
				pool.push_back( it2->first );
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
	if( countRegions( player ) == countPlayableRegions() )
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

/// Applies the outcome of an attack by token armyIndex on province target.
static void resolveAttack( Int armyIndex, Int target, Bool attackerWon )
{
	const Int attacker = s_state.armies[armyIndex].faction;
	const Int defender = s_state.owner[target];

	UnicodeString line;
	if( attackerWon )
	{
		line.format( L"%ls took %ls from %ls.", s_factionName[attacker], provinceName( target ), ownerName( defender ) );

		// the defending tokens in the province are destroyed; erase from the back so indices stay valid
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

		if( defender != FACTION_NONE && countRegions( defender ) == 0 )
		{
			addLog( line );
			line.format( L"%ls is wiped off the map!", s_factionName[defender] );
		}
	}
	else
	{
		line.format( L"%ls failed to take %ls from %ls.", s_factionName[attacker], provinceName( target ), ownerName( defender ) );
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
		for( size_t j = 0; j < s_state.armies.size(); ++j )
		{
			if( s_state.armies[j].faction == faction && !s_state.armies[j].moved )
			{
				armyIndex = (Int)j;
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
		const std::vector<Int> &neighbors = s_provinces[army.region].neighbors;
		for( size_t n = 0; n < neighbors.size(); ++n )
		{
			const Int r = neighbors[n];
			if( isPlayable( r ) && s_state.owner[r] != faction )
				enemyNeighbors.push_back( r );
		}

		if( enemyNeighbors.empty() || randomInt( 100 ) >= s_config.aiAttackChance )
			continue;

		const Int target = enemyNeighbors[ randomInt( (Int)enemyNeighbors.size() ) ];
		if( s_state.owner[target] == s_state.playerFaction )
		{
			s_state.battlePending = TRUE;
			s_state.battlePlayerAttacks = FALSE;
			s_state.battleArmy = armyIndex;
			s_state.battleTarget = target;
			UnicodeString line;
			line.format( L"%ls attacks your %ls!", s_factionName[faction], provinceName( target ) );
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
	if( enemy < 0 || enemy >= FACTION_COUNT )
		return;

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
	aiSlot.setState( s_config.aiSlot );
	aiSlot.setPlayerTemplate( findPlayerTemplateIndex( enemy ) );
	aiSlot.setColor( s_factionColorIndex[enemy] );
	TheSkirmishGameInfo->setSlot( 1, aiSlot );

	Money startingCash = TheMultiplayerSettings->getDefaultStartingMoney();
	if( s_config.startingCash > 0 )
	{
		startingCash.setStartingCash( (UnsignedInt)s_config.startingCash );
	}

	TheSkirmishGameInfo->setSeed( (Int)time( nullptr ) );
	TheSkirmishGameInfo->setStartingCash( startingCash );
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
	msg->appendIntegerArgument( s_config.battleFPS );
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

static Color factionColor( Int faction, Int boost )
{
	Int r, g, b;
	switch( faction )
	{
		case FACTION_USA:   r = 45;  g = 80;  b = 175; break;
		case FACTION_CHINA: r = 175; g = 45;  b = 45;  break;
		case FACTION_GLA:   r = 55;  g = 140; b = 55;  break;
		default:            r = 95;  g = 95;  b = 95;  break;
	}
	r = std::max( 0, std::min( 255, r + boost ) );
	g = std::max( 0, std::min( 255, g + boost ) );
	b = std::max( 0, std::min( 255, b + boost ) );
	return GameMakeColor( (UnsignedByte)r, (UnsignedByte)g, (UnsignedByte)b, 255 );
}

static Int toScreenX( Int mapX ) { return s_mapX0 + (Int)(mapX * s_mapScale); }
static Int toScreenY( Int mapY ) { return s_mapY0 + (Int)(mapY * s_mapScale); }

/// Province under a screen position, or -1.
static Int provinceAtScreen( Int x, Int y )
{
	if( s_provinceMap.empty() || s_mapScale <= 0.0f )
		return -1;
	const Int mx = (Int)((x - s_mapX0) / s_mapScale);
	const Int my = (Int)((y - s_mapY0) / s_mapScale);
	if( x < s_mapX0 || y < s_mapY0 || mx >= s_mapPixelWidth || my >= s_mapPixelHeight )
		return -1;
	const Int id = s_provinceMap[ my * s_mapPixelWidth + mx ];
	return isValidProvince( id ) ? id : -1;
}

static void updateHoverText()
{
	if( s_hoverText == nullptr )
		return;
	UnicodeString text;
	if( isValidProvince( s_hoverRegion ) && s_state.active && !s_choosingFaction )
	{
		const Int owner = s_state.owner[s_hoverRegion];
		if( owner == FACTION_NONE )
			text.format( L"%ls  -  not in play yet", provinceName( s_hoverRegion ) );
		else
			text.format( L"%ls  -  %ls  -  armies: %d", provinceName( s_hoverRegion ), s_factionName[owner], countArmiesIn( s_hoverRegion ) );
		if( s_haveStats )
		{
			const ProvinceDef &def = s_provinces[s_hoverRegion];
			UnicodeString stats;
			stats.format( L"  -  Population %ls  -  Resources %d  -  Industry %d",
				formatPopulation( (Real)def.population ).str(), def.resources, def.industry );
			text.concat( stats );
		}
	}
	GadgetStaticTextSetText( s_hoverText, text );
}

static void refreshUI()
{
	if( s_parent == nullptr )
		return;

	const Bool haveData = s_dataError.isEmpty();
	const Bool showMap = haveData && s_state.active && !s_choosingFaction;
	const Int player = s_state.playerFaction;

	for( Int f = 0; f < FACTION_COUNT; ++f )
		s_buttonFaction[f]->winHide( !haveData || showMap );

	UnicodeString title;
	if( showMap )
		title.format( L"GLOBAL CAMPAIGN  -  Turn %d  -  You are %ls  -  %d / %d provinces",
			s_state.turn, s_factionName[player], countRegions( player ), countPlayableRegions() );
	else
		title = UnicodeString( L"GLOBAL CAMPAIGN" );
	GadgetStaticTextSetText( s_titleText, title );

	UnicodeString status;
	if( !haveData )
		status = s_dataError;
	else if( !showMap )
		status = UnicodeString( L"Choose your faction. Start conditions come from Data\\GlobalCampaign\\StartConditions.ini." );
	else if( s_state.gameOver )
		status = s_state.playerWon ? UnicodeString( L"VICTORY! Europe is yours. Start a new campaign to play again." )
			: UnicodeString( L"DEFEAT. Start a new campaign to try again." );
	else if( s_state.battlePending )
	{
		const Int target = s_state.battleTarget;
		if( s_state.battlePlayerAttacks )
			status.format( L"Attack %ls (%ls) from %ls? Press To battle! or Cancel.", provinceName( target ),
				ownerName( s_state.owner[target] ), provinceName( s_state.armies[s_state.battleArmy].region ) );
		else
			status.format( L"%ls attacks your %ls! Press To battle! to defend it.",
				s_factionName[s_state.armies[s_state.battleArmy].faction], provinceName( target ) );
	}
	else if( isValidProvince( s_selectedRegion ) )
		status.format( L"Army in %ls selected. Click a highlighted neighbour to move or attack. Right click cancels.", provinceName( s_selectedRegion ) );
	else
		status = UnicodeString( L"Click your province with a yellow marker to pick an army. End turn when done." );
	GadgetStaticTextSetText( s_statusText, status );

	updateHoverText();

	for( Int i = 0; i < LOG_LINES; ++i )
	{
		GameWindow *text = s_logText[i];
		text->winHide( !showMap );
		GadgetStaticTextSetText( text, i < (Int)s_log.size() ? s_log[i] : UnicodeString::TheEmptyString );
	}

	UnicodeString statLines[STAT_LINES];
	if( showMap )
	{
		const FactionTotals totals = getFactionTotals( player );
		statLines[0].format( L"YOUR EMPIRE (%ls)", s_factionName[player] );
		statLines[1].format( L"Provinces: %d / %d", totals.provinces, countPlayableRegions() );
		if( s_haveStats )
		{
			statLines[2].format( L"Population: %ls", formatPopulation( totals.population ).str() );
			statLines[3].format( L"Resources: %d", totals.resources );
			statLines[4].format( L"Industry: %d", totals.industry );
		}
		else
			statLines[2] = UnicodeString( L"(no ProvinceStats.ini)" );
	}
	for( Int s = 0; s < STAT_LINES; ++s )
	{
		s_statText[s]->winHide( !showMap );
		GadgetStaticTextSetText( s_statText[s], statLines[s] );
	}

	const Bool canAct = showMap && !s_state.gameOver;
	s_buttonEndTurn->winHide( !canAct || s_state.battlePending );
	s_buttonBattle->winHide( !canAct || !s_state.battlePending );
	s_buttonCancel->winHide( !canAct || !s_state.battlePending || !s_state.battlePlayerAttacks );
	s_buttonNew->winHide( !showMap );
}

static void onRegionClicked( Int region )
{
	if( s_state.gameOver || s_state.battlePending || s_state.aiTurn || !isValidProvince( region ) )
		return;

	const Int player = s_state.playerFaction;
	const Bool canPick = (s_state.owner[region] == player && findReadyArmy( player, region ) >= 0);

	if( !isValidProvince( s_selectedRegion ) || region == s_selectedRegion )
	{
		s_selectedRegion = (region == s_selectedRegion || !canPick) ? -1 : region;
		return;
	}

	if( !areNeighbors( s_selectedRegion, region ) || !isPlayable( region ) )
	{
		s_selectedRegion = canPick ? region : -1;	// pick another army instead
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

static void drawProvince( Int id, Color color )
{
	const ProvinceDef &def = s_provinces[id];
	if( def.image == nullptr )
		return;
	const Int x1 = toScreenX( def.left );
	const Int y1 = toScreenY( def.top );
	const Int x2 = toScreenX( def.left + def.image->getImageWidth() );
	const Int y2 = toScreenY( def.top + def.image->getImageHeight() );
	TheDisplay->drawImage( def.image, x1, y1, x2, y2, color );
}

static void drawArmyMarker( Int id )
{
	const Int count = countArmiesIn( id );
	if( count <= 0 )
		return;

	const Int owner = s_state.owner[id];
	const Bool ready = (owner == s_state.playerFaction) && countArmies( owner, id, TRUE ) > 0 && !s_state.aiTurn;

	DisplayString *ds = (id < (Int)s_armyStrings.size()) ? s_armyStrings[id] : nullptr;
	if( ds && s_armyStringCount[id] != count )
	{
		UnicodeString text;
		text.format( L"%d", count );
		ds->setText( text );
		s_armyStringCount[id] = count;
	}

	Int textW = 8, textH = 12;
	if( ds )
		ds->getSize( &textW, &textH );
	const Int w = std::max( textW + 8, 16 );
	const Int h = std::max( textH + 2, 14 );
	const Int x = toScreenX( s_provinces[id].centerX ) - w / 2;
	const Int y = toScreenY( s_provinces[id].centerY ) - h / 2;

	TheDisplay->drawFillRect( x, y, w, h, factionColor( owner, -20 ) );
	const Color border = ready ? GameMakeColor( 255, 230, 0, 255 ) : GameMakeColor( 230, 230, 230, 255 );
	TheDisplay->drawOpenRect( x, y, w, h, ready ? 2.0f : 1.0f, border );
	if( ds )
		ds->draw( x + (w - textW) / 2, y + (h - textH) / 2, GameMakeColor( 255, 255, 255, 255 ), GameMakeColor( 0, 0, 0, 255 ) );
}

static void drawCampaignBackground( GameWindow *window, WinInstanceData *instData )
{
	Int width, height;
	window->winGetSize( &width, &height );
	TheDisplay->drawFillRect( 0, 0, width, height, GameMakeColor( 12, 16, 24, 255 ) );

	if( !s_dataError.isEmpty() || !s_state.active || s_choosingFaction )
		return;

	// sea
	const Int mapW = (Int)(s_mapPixelWidth * s_mapScale);
	const Int mapH = (Int)(s_mapPixelHeight * s_mapScale);
	TheDisplay->drawFillRect( s_mapX0, s_mapY0, mapW, mapH, GameMakeColor( 22, 34, 52, 255 ) );

	// hover
	const MouseIO *mouse = TheMouse ? TheMouse->getMouseStatus() : nullptr;
	const Int hover = mouse ? provinceAtScreen( mouse->pos.x, mouse->pos.y ) : -1;
	if( hover != s_hoverRegion )
	{
		s_hoverRegion = hover;
		updateHoverText();
	}

	// provinces
	for( Int id = 1; id <= s_provinceCount; ++id )
	{
		const Int owner = s_state.owner[id];
		Int boost = 0;
		if( id == s_hoverRegion && owner != FACTION_NONE )
			boost += 35;
		if( isValidProvince( s_selectedRegion ) )
		{
			if( id == s_selectedRegion )
				boost += 70;
			else if( isPlayable( id ) && areNeighbors( s_selectedRegion, id ) )
				boost += 45;
		}
		Color color = factionColor( owner, boost );
		if( s_state.battlePending && id == s_state.battleTarget )
			color = GameMakeColor( 230, 190, 40, 255 );
		drawProvince( id, color );
	}

	// sea crossings
	for( size_t i = 0; i < s_links.size(); ++i )
	{
		const ProvinceDef &a = s_provinces[s_links[i].first];
		const ProvinceDef &b = s_provinces[s_links[i].second];
		TheDisplay->drawLine( toScreenX( a.centerX ), toScreenY( a.centerY ), toScreenX( b.centerX ), toScreenY( b.centerY ),
			2.0f, GameMakeColor( 200, 200, 220, 200 ) );
	}

	// armies
	for( Int armyId = 1; armyId <= s_provinceCount; ++armyId )
		drawArmyMarker( armyId );
}

static WindowMsgHandledType campaignInput( GameWindow *window, UnsignedInt msg, WindowMsgData mData1, WindowMsgData mData2 )
{
	switch( msg )
	{
		case GWM_LEFT_DOWN:
		case GWM_RIGHT_DOWN:
			return MSG_HANDLED;

		case GWM_LEFT_UP:
		{
			const Int x = (Int)LOLONGTOSHORT( mData1 );
			const Int y = (Int)HILONGTOSHORT( mData1 );
			const Int id = provinceAtScreen( x, y );
			if( id > 0 && s_state.active && !s_choosingFaction )
			{
				onRegionClicked( id );
				refreshUI();
			}
			return MSG_HANDLED;
		}

		case GWM_RIGHT_UP:
			s_selectedRegion = -1;
			refreshUI();
			return MSG_HANDLED;

		default:
			break;
	}
	return MSG_IGNORED;
}

static WindowMsgHandledType campaignSystem( GameWindow *window, UnsignedInt msg, WindowMsgData mData1, WindowMsgData mData2 )
{
	switch( msg )
	{
		case GWM_CREATE:
			return MSG_HANDLED;

		case GWM_DESTROY:
		{
			for( size_t i = 0; i < s_armyStrings.size(); ++i )
				if( s_armyStrings[i] )
					TheDisplayStringManager->freeDisplayString( s_armyStrings[i] );
			s_armyStrings.clear();
			s_armyStringCount.clear();
			s_parent = nullptr;
			return MSG_HANDLED;
		}

		case GWM_INPUT_FOCUS:
			if( mData1 == TRUE )
				*(Bool *)mData2 = TRUE;
			return MSG_HANDLED;

		case GBM_SELECTED:
		{
			GameWindow *control = (GameWindow *)mData1;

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
	if( !s_dataLoaded )
		loadCampaignData();
	if( s_dataError.isEmpty() )
		loadProvinceStats();

	if( !s_stateLoaded && s_dataError.isEmpty() )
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
	s_hoverRegion = -1;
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

	if( !s_dataLoaded )
		loadCampaignData();

	const Int width = (Int)TheDisplay->getWidth();
	const Int height = (Int)TheDisplay->getHeight();

	WinInstanceData instData;
	instData.init();
	BitSet( instData.m_style, GWS_USER_WINDOW );
	s_parent = TheWindowManager->winCreate( nullptr, WIN_STATUS_ENABLED, 0, 0, width, height, campaignSystem, &instData );
	if( s_parent == nullptr )
		return FALSE;
	s_parent->winSetDrawFunc( drawCampaignBackground );
	s_parent->winSetInputFunc( campaignInput );
	s_parent->winSetWindowId( TheNameKeyGenerator->nameToKey( "GlobalCampaign.wnd:Parent" ) );

	const Int margin = width / 60;
	const Int panelWidth = width / 5;
	const Int lineHeight = height / 36;

	s_areaLeft = margin;
	s_areaTop = lineHeight * 4;
	s_areaWidth = width - panelWidth - margin * 3;
	s_areaHeight = height - s_areaTop - lineHeight * 3;

	// fit the map into the area, keeping its aspect ratio
	if( s_mapPixelWidth > 0 && s_mapPixelHeight > 0 )
	{
		const Real sx = (Real)s_areaWidth / (Real)s_mapPixelWidth;
		const Real sy = (Real)s_areaHeight / (Real)s_mapPixelHeight;
		s_mapScale = std::min( sx, sy );
		s_mapX0 = s_areaLeft + (s_areaWidth - (Int)(s_mapPixelWidth * s_mapScale)) / 2;
		s_mapY0 = s_areaTop + (s_areaHeight - (Int)(s_mapPixelHeight * s_mapScale)) / 2;
	}

	GameFont *titleFont = TheWindowManager->winFindFont( "Arial", 18, TRUE );
	GameFont *textFont = TheWindowManager->winFindFont( "Arial", 12, FALSE );
	s_markerFont = TheWindowManager->winFindFont( "Arial", 10, TRUE );

	s_titleText = makeText( margin, lineHeight / 2, width - margin * 2, lineHeight, titleFont );
	s_statusText = makeText( margin, lineHeight * 3 / 2, width - margin * 2, lineHeight, textFont );
	s_hoverText = makeText( margin, lineHeight * 5 / 2, width - margin * 2, lineHeight, textFont );
	s_hoverText->winSetEnabledTextColors( GameMakeColor( 255, 220, 120, 255 ), GameMakeColor( 0, 0, 0, 255 ) );

	const Int panelLeft = width - panelWidth - margin;
	for( Int i = 0; i < LOG_LINES; ++i )
		s_logText[i] = makeText( panelLeft, s_areaTop + i * lineHeight, panelWidth, lineHeight, textFont );

	s_armyStrings.assign( s_provinceCount + 1, (DisplayString *)nullptr );
	s_armyStringCount.assign( s_provinceCount + 1, -1 );
	for( Int id = 1; id <= s_provinceCount; ++id )
	{
		DisplayString *ds = TheDisplayStringManager->newDisplayString();
		if( ds )
			ds->setFont( s_markerFont );
		s_armyStrings[id] = ds;
	}

	const Int buttonWidth = panelWidth / 2 - margin / 2;
	const Int buttonHeight = lineHeight + lineHeight / 3;
	const Int buttonsTop = s_areaTop + (LOG_LINES + 1) * lineHeight;
	s_buttonEndTurn = makeButton( panelLeft, buttonsTop, panelWidth, buttonHeight, L"End turn" );
	s_buttonBattle = makeButton( panelLeft, buttonsTop, buttonWidth, buttonHeight, L"To battle!" );
	s_buttonCancel = makeButton( panelLeft + panelWidth - buttonWidth, buttonsTop, buttonWidth, buttonHeight, L"Cancel" );
	const Int statsTop = buttonsTop + buttonHeight + lineHeight;
	for( Int s = 0; s < STAT_LINES; ++s )
	{
		s_statText[s] = makeText( panelLeft, statsTop + s * lineHeight, panelWidth, lineHeight, s == 0 ? s_markerFont : textFont );
		if( s == 0 )
			s_statText[s]->winSetEnabledTextColors( GameMakeColor( 255, 220, 120, 255 ), GameMakeColor( 0, 0, 0, 255 ) );
	}

	s_buttonNew = makeButton( panelLeft, height - lineHeight * 2 - buttonHeight, buttonWidth, buttonHeight, L"New campaign" );
	s_buttonBack = makeButton( panelLeft + panelWidth - buttonWidth, height - lineHeight * 2 - buttonHeight, buttonWidth, buttonHeight, L"Back" );

	const Int factionButtonWidth = width / 6;
	for( Int f = 0; f < FACTION_COUNT; ++f )
	{
		UnicodeString text;
		text.format( L"Play as %ls", s_factionName[f] );
		s_buttonFaction[f] = makeButton( width / 2 - factionButtonWidth / 2, height / 3 + f * buttonHeight * 2,
			factionButtonWidth, buttonHeight, text.str() );
		GadgetButtonSetEnabledColor( s_buttonFaction[f], factionColor( f, 0 ) );
		GadgetButtonSetHiliteColor( s_buttonFaction[f], factionColor( f, 50 ) );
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
