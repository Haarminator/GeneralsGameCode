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

// FILE: TestCheatXlat.cpp ////////////////////////////////////////////////////////////////////////
// Desc: Caps+1 toggles instant and free building, production and research for the local player.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "GameClient/InGameUI.h"
#include "GameClient/KeyDefs.h"
#include "GameClient/Shell.h"
#include "GameClient/TestCheatXlat.h"
#include "GameLogic/GameLogic.h"

TestCheatTranslator::TestCheatTranslator() : m_capsDown( FALSE )
{
}

TestCheatTranslator::~TestCheatTranslator()
{
}

static void toggleTestBuildMode()
{
	if( TheGameLogic->isInMultiplayerGame() )
	{
		TheInGameUI->message( UnicodeString( L"Instant/free build is singleplayer only." ) );
		return;
	}
	Player *player = ThePlayerList->getLocalPlayer();
	if( player == nullptr )
		return;

	const Bool enable = !player->isTestBuildMode();
	player->setTestBuildMode( enable );
	TheInGameUI->message( enable ? UnicodeString( L"TEST MODE: instant & free building ON" )
	                             : UnicodeString( L"TEST MODE: instant & free building OFF" ) );
}

GameMessageDisposition TestCheatTranslator::translateGameMessage( const GameMessage *msg )
{
	if( TheGameLogic == nullptr || TheInGameUI == nullptr || !TheGameLogic->isInInteractiveGame() )
		return KEEP_MESSAGE;
	if( TheShell && TheShell->isShellActive() )
		return KEEP_MESSAGE;

	if( msg->getType() != GameMessage::MSG_RAW_KEY_DOWN && msg->getType() != GameMessage::MSG_RAW_KEY_UP )
		return KEEP_MESSAGE;

	const Int key = msg->getArgument( 0 )->integer;
	const Int state = msg->getArgument( 1 )->integer;
	const Bool isPressed = !BitIsSet( state, KEY_STATE_UP );
	const Bool isRepeat = BitIsSet( state, KEY_STATE_AUTOREPEAT );

	if( key == KEY_CAPS )
	{
		m_capsDown = isPressed;
		return KEEP_MESSAGE;
	}
	if( key == KEY_1 && m_capsDown )
	{
		if( isPressed && !isRepeat )
			toggleTestBuildMode();
		return DESTROY_MESSAGE;	// don't select control group 1
	}
	return KEEP_MESSAGE;
}
