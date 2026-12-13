/*
**	Command & Conquer Generals Zero Hour(tm)
**	Direct (WASD) control translator.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
*/

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/MessageStream.h"
#include "Common/Player.h"
#include "Common/PlayerList.h"
#include "GameClient/DirectControlXlat.h"
#include "GameClient/Drawable.h"
#include "GameClient/InGameUI.h"
#include "GameClient/KeyDefs.h"
#include "GameClient/Mouse.h"
#include "GameClient/Shell.h"
#include "GameClient/View.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object.h"

//-------------------------------------------------------------------------------------------------
DirectControlTranslator::DirectControlTranslator()
{
	m_active = FALSE;
	m_objectID = INVALID_ID;
	m_forward = m_back = m_left = m_right = m_fire = FALSE;
	m_mousePos.x = m_mousePos.y = 0;
	m_aim.zero();
	m_targetID = INVALID_ID;
	m_lastSentTargetID = INVALID_ID;
	m_lastSentFlags = 0;
	m_lastSentAim.zero();
	m_lastSentFrame = 0;
}

//-------------------------------------------------------------------------------------------------
DirectControlTranslator::~DirectControlTranslator()
{
}

//-------------------------------------------------------------------------------------------------
Int DirectControlTranslator::buildFlags() const
{
	if (!m_active)
		return 0;

	Int flags = DIRECTCONTROL_ACTIVE;
	if (m_forward)	flags |= DIRECTCONTROL_FORWARD;
	if (m_back)			flags |= DIRECTCONTROL_BACK;
	if (m_left)			flags |= DIRECTCONTROL_LEFT;
	if (m_right)		flags |= DIRECTCONTROL_RIGHT;
	if (m_fire)			flags |= DIRECTCONTROL_FIRE;
	return flags;
}

//-------------------------------------------------------------------------------------------------
void DirectControlTranslator::sendState(Bool force)
{
	if (m_objectID == INVALID_ID)
		return;

	Int flags = buildFlags();
	UnsignedInt now = TheGameLogic->getFrame();

	if (!force)
	{
		Real dx = m_aim.x - m_lastSentAim.x;
		Real dy = m_aim.y - m_lastSentAim.y;
		Bool aimMoved = (dx*dx + dy*dy) > 4.0f;
		if (flags == m_lastSentFlags && !aimMoved && m_targetID == m_lastSentTargetID)
			return;
		// don't spam more than one aim-only update per logic frame
		if (flags == m_lastSentFlags && now == m_lastSentFrame)
			return;
	}

	GameMessage *msg = TheMessageStream->appendMessage( GameMessage::MSG_DIRECT_CONTROL );
	msg->appendIntegerArgument( flags );
	msg->appendObjectIDArgument( m_objectID );
	msg->appendLocationArgument( m_aim );
	msg->appendObjectIDArgument( m_targetID );

	m_lastSentFlags = flags;
	m_lastSentTargetID = m_targetID;
	m_lastSentAim = m_aim;
	m_lastSentFrame = now;
}

//-------------------------------------------------------------------------------------------------
void DirectControlTranslator::updateAim()
{
	if (TheTacticalView == nullptr)
		return;

	Coord3D world;
	if (TheTacticalView->screenToTerrain( &m_mousePos, &world ))
		m_aim = world;

	// is there a unit under the cursor? (not our own ride)
	m_targetID = INVALID_ID;
	Drawable *draw = TheTacticalView->pickDrawable( &m_mousePos, TRUE,
		(PickType)(PICK_TYPE_SELECTABLE | PICK_TYPE_FORCEATTACKABLE) );
	Object *obj = draw ? draw->getObject() : nullptr;
	if (obj && obj->getID() != m_objectID && !obj->isEffectivelyDead())
		m_targetID = obj->getID();
}

//-------------------------------------------------------------------------------------------------
void DirectControlTranslator::tryEnter()
{
	if (TheInGameUI->getSelectCount() != 1)
	{
		TheInGameUI->message( UnicodeString(L"Direct control: select exactly one vehicle first.") );
		return;
	}

	Drawable *draw = TheInGameUI->getFirstSelectedDrawable();
	Object *obj = draw ? draw->getObject() : nullptr;
	if (obj == nullptr || obj->isEffectivelyDead() ||
			obj->getControllingPlayer() != ThePlayerList->getLocalPlayer() ||
			obj->getAI() == nullptr ||
			!obj->isKindOf( KINDOF_VEHICLE ) ||
			obj->isKindOf( KINDOF_AIRCRAFT ) ||
			obj->isKindOf( KINDOF_IMMOBILE ))
	{
		TheInGameUI->message( UnicodeString(L"Direct control: this unit can't be driven.") );
		return;
	}

	m_active = TRUE;
	m_objectID = obj->getID();
	m_forward = m_back = m_left = m_right = m_fire = FALSE;
	if (TheMouse)
		m_mousePos = TheMouse->getMouseStatus()->pos;
	m_aim = *obj->getPosition();
	updateAim();

	TheInGameUI->message( UnicodeString(L"Direct control ON: WASD drive, mouse aim, LMB fire, ` to exit.") );
	sendState(TRUE);
}

//-------------------------------------------------------------------------------------------------
void DirectControlTranslator::leave()
{
	if (!m_active)
		return;

	m_active = FALSE;
	m_forward = m_back = m_left = m_right = m_fire = FALSE;
	sendState(TRUE);	// flags == 0 -> logic gives the unit back to its AI
	m_objectID = INVALID_ID;
	TheInGameUI->message( UnicodeString(L"Direct control OFF.") );
}

//-------------------------------------------------------------------------------------------------
GameMessageDisposition DirectControlTranslator::translateGameMessage(const GameMessage *msg)
{
	if (TheGameLogic == nullptr || TheInGameUI == nullptr || !TheGameLogic->isInInteractiveGame())
		return KEEP_MESSAGE;
	if (TheShell && TheShell->isShellActive())
		return KEEP_MESSAGE;

	switch (msg->getType())
	{
		//-----------------------------------------------------------------------------
		case GameMessage::MSG_RAW_KEY_DOWN:
		case GameMessage::MSG_RAW_KEY_UP:
		{
			Int key = msg->getArgument( 0 )->integer;
			Int state = msg->getArgument( 1 )->integer;
			Bool isPressed = !BitIsSet( state, KEY_STATE_UP );
			Bool isRepeat = BitIsSet( state, KEY_STATE_AUTOREPEAT );

			if (key == KEY_TICK)
			{
				if (isPressed && !isRepeat)
				{
					if (m_active)
						leave();
					else
						tryEnter();
				}
				return DESTROY_MESSAGE;
			}

			if (!m_active)
				break;

			switch (key)
			{
				case KEY_W: m_forward = isPressed; break;
				case KEY_S: m_back = isPressed; break;
				case KEY_A: m_left = isPressed; break;
				case KEY_D: m_right = isPressed; break;
				case KEY_ESC:
					if (isPressed && !isRepeat)
						leave();
					return DESTROY_MESSAGE;
				default:
					return KEEP_MESSAGE;	// all other hotkeys keep working
			}
			sendState(FALSE);
			return DESTROY_MESSAGE;	// don't let WASD trigger hotkeys while driving
		}

		//-----------------------------------------------------------------------------
		case GameMessage::MSG_RAW_MOUSE_POSITION:
		{
			m_mousePos = msg->getArgument( 0 )->pixel;
			break;
		}

		//-----------------------------------------------------------------------------
		case GameMessage::MSG_RAW_MOUSE_LEFT_BUTTON_DOWN:
		case GameMessage::MSG_RAW_MOUSE_LEFT_DOUBLE_CLICK:
		{
			if (!m_active)
				break;
			m_mousePos = msg->getArgument( 0 )->pixel;
			updateAim();
			m_fire = TRUE;
			sendState(FALSE);
			return DESTROY_MESSAGE;	// fire instead of (de)selecting
		}

		case GameMessage::MSG_RAW_MOUSE_LEFT_BUTTON_UP:
		{
			if (!m_active)
				break;
			m_fire = FALSE;
			sendState(FALSE);
			return DESTROY_MESSAGE;
		}

		case GameMessage::MSG_RAW_MOUSE_LEFT_CLICK:
		case GameMessage::MSG_RAW_MOUSE_LEFT_DRAG:
		{
			if (m_active)
				return DESTROY_MESSAGE;
			break;
		}

		//-----------------------------------------------------------------------------
		case GameMessage::MSG_FRAME_TICK:
		{
			if (!m_active)
				break;

			Object *obj = TheGameLogic->findObjectByID( m_objectID );
			if (obj == nullptr || obj->isEffectivelyDead())
			{
				// our ride is gone
				m_active = FALSE;
				m_objectID = INVALID_ID;
				TheInGameUI->message( UnicodeString(L"Direct control OFF: vehicle lost.") );
				break;
			}

			updateAim();
			sendState(FALSE);
			break;
		}

		default:
			break;
	}

	return KEEP_MESSAGE;
}
