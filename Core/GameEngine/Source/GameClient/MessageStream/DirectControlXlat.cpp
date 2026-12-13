/*
**	Command & Conquer Generals Zero Hour(tm)
**	Direct (WASD) control translator + HUD.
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
#include "GameClient/Color.h"
#include "GameClient/DirectControlXlat.h"
#include "GameClient/Display.h"
#include "GameClient/DisplayString.h"
#include "GameClient/DisplayStringManager.h"
#include "GameClient/Drawable.h"
#include "GameClient/GameFont.h"
#include "GameClient/GlobalLanguage.h"
#include "GameClient/InGameUI.h"
#include "GameClient/KeyDefs.h"
#include "GameClient/Mouse.h"
#include "GameClient/Shell.h"
#include "GameClient/View.h"
#include "GameLogic/GameLogic.h"
#include "GameLogic/Object.h"
#include "GameLogic/TerrainLogic.h"
#include "GameLogic/Weapon.h"

DirectControlTranslator *TheDirectControl = nullptr;

//-------------------------------------------------------------------------------------------------
DirectControlTranslator::DirectControlTranslator()
{
	Int i;
	m_active = FALSE;
	m_objectID = INVALID_ID;
	m_forward = m_back = m_left = m_right = m_fire = FALSE;
	m_mousePos.x = m_mousePos.y = 0;
	m_aim.zero();
	m_targetID = INVALID_ID;
	m_lastSentFlags = 0;
	m_lastSentAim.zero();
	m_lastSentTargetID = INVALID_ID;
	m_lastSentFrame = 0;
	for (i = 0; i < MAX_SLOTS; ++i)
	{
		m_reloadTotal[i] = 0;
		m_reloadLastRemain[i] = 0;
	}
	for (i = 0; i < MAX_TEXTS; ++i)
		m_texts[i] = nullptr;
	m_savedMaxCameraHeight = 0.0f;
	m_savedCameraHeight = 0.0f;
	m_capsDown = FALSE;
	m_chaseCam = FALSE;
	m_chaseSavedAngle = 0.0f;
	m_chaseSavedPitch = 0.0f;
	m_chaseSavedHeight = 0.0f;

	TheDirectControl = this;
}

//-------------------------------------------------------------------------------------------------
DirectControlTranslator::~DirectControlTranslator()
{
	if (TheDirectControl == this)
		TheDirectControl = nullptr;

	for (Int i = 0; i < MAX_TEXTS; ++i)
	{
		if (m_texts[i] && TheDisplayStringManager)
			TheDisplayStringManager->freeDisplayString(m_texts[i]);
		m_texts[i] = nullptr;
	}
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
	m_lastSentAim = m_aim;
	m_lastSentTargetID = m_targetID;
	m_lastSentFrame = now;
}

//-------------------------------------------------------------------------------------------------
void DirectControlTranslator::updateAim()
{
	if (TheTacticalView == nullptr)
		return;

	Coord3D world;
	if (TheTacticalView->screenToTerrain( &m_mousePos, &world ))
	{
		m_aim = world;
	}
	else if (m_chaseCam)
	{
		// cursor is up in the sky: aim far away straight ahead of the camera
		Object *me = TheGameLogic->findObjectByID( m_objectID );
		if (me)
		{
			Real a = TheTacticalView->getAngle() + WWMATH_HALF_PI;
			m_aim = *me->getPosition();
			m_aim.x += Cos(a) * 1000.0f;
			m_aim.y += Sin(a) * 1000.0f;
			m_aim.z = TheTerrainLogic->getGroundHeight(m_aim.x, m_aim.y);
		}
	}

	// is there a unit under the cursor? (not our own ride)
	m_targetID = INVALID_ID;
	Drawable *draw = TheTacticalView->pickDrawable( &m_mousePos, TRUE,
		(PickType)(PICK_TYPE_SELECTABLE | PICK_TYPE_FORCEATTACKABLE) );
	Object *obj = draw ? draw->getObject() : nullptr;
	if (obj && obj->getID() != m_objectID && !obj->isEffectivelyDead())
	{
		// clicking on one of our own riders (Overlord gattling...) counts as clicking on us
		if (obj->getContainedBy() == nullptr || obj->getContainedBy()->getID() != m_objectID)
			m_targetID = obj->getID();
	}
}

//-------------------------------------------------------------------------------------------------
void DirectControlTranslator::keepCameraAndSelection(Object *obj)
{
	// camera glued to the vehicle. We centre it ourselves every frame instead of using the engine's
	// camera lock, which hides/re-renders the locked object and doesn't get along with Overlord riders.
	if (TheTacticalView)
	{
		// follow the smoothed (rendered) position, not the 30 Hz logic one, or the world judders
		Coord3D p = *obj->getPosition();
		Real heading = obj->getOrientation();
#if RTS_ZEROHOUR
		if (Drawable *d = obj->getDrawable())
			d->getInterpolatedPosition(&p, &heading);
#endif
		if (m_chaseCam)
		{
			// swing around behind the hull (same convention the engine uses to follow aircraft)
			const Real CHASE_TURN_RATE = 0.12f;	// fraction of the remaining turn per frame
			const Real CHASE_LEAD = 60.0f;			// look a bit ahead so the vehicle sits low in the frame
			Real ideal = heading - WWMATH_HALF_PI;
			Real diff = WWMath::Normalize_Angle( ideal - TheTacticalView->getAngle() );
			TheTacticalView->setAngle( TheTacticalView->getAngle() + diff * CHASE_TURN_RATE );
			p.x += Cos(heading) * CHASE_LEAD;
			p.y += Sin(heading) * CHASE_LEAD;
			p.z = TheTerrainLogic->getGroundHeight(p.x, p.y);
		}
		TheTacticalView->lookAt( &p );
	}

	// and the vehicle stays the one and only selected unit
	Drawable *draw = obj->getDrawable();
	if (draw && (TheInGameUI->getSelectCount() != 1 || !TheInGameUI->isDrawableSelected( draw->getID() )))
	{
		TheInGameUI->deselectAllDrawables();
		TheInGameUI->selectDrawable( draw );
	}
}

//-------------------------------------------------------------------------------------------------
void DirectControlTranslator::setChaseCamera(Bool on, Object *obj)
{
	if (TheTacticalView == nullptr || on == m_chaseCam)
		return;

	if (on)
	{
		const Real CHASE_PITCH_DEG = 18.0f;		// lower = more "over the shoulder"
		const Real CHASE_HEIGHT_SCALE = 0.45f;	// share of the max zoom-out height
		m_chaseSavedAngle = TheTacticalView->getAngle();
		m_chaseSavedPitch = TheTacticalView->getPitch();
		m_chaseSavedHeight = TheTacticalView->getHeightAboveGround();
		TheTacticalView->setPitch( DEG_TO_RADF(CHASE_PITCH_DEG) );
		TheTacticalView->setHeightAboveGround( TheTacticalView->getMaxHeightAboveGround() * CHASE_HEIGHT_SCALE );
		if (obj)
			TheTacticalView->setAngle( obj->getOrientation() - WWMATH_HALF_PI );	// start already behind
	}
	else
	{
		TheTacticalView->setAngle( m_chaseSavedAngle );
		TheTacticalView->setPitch( m_chaseSavedPitch );
		TheTacticalView->setHeightAboveGround( m_chaseSavedHeight );
	}
	m_chaseCam = on;
}

//-------------------------------------------------------------------------------------------------
void DirectControlTranslator::toggleTestCheats()
{
	if (TheGameLogic->isInMultiplayerGame())
	{
		TheInGameUI->message( UnicodeString(L"Instant/free build is singleplayer only.") );
		return;
	}
	Player *player = ThePlayerList->getLocalPlayer();
	if (player == nullptr)
		return;

	Bool enable = !player->isTestBuildMode();
	player->setTestBuildMode( enable );
	TheInGameUI->message( enable ? UnicodeString(L"TEST MODE: instant & free building ON")
	                             : UnicodeString(L"TEST MODE: instant & free building OFF") );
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
#if RTS_ZEROHOUR
	draw->setRenderInterpolation( TRUE );
#endif
	m_forward = m_back = m_left = m_right = m_fire = FALSE;
	for (Int i = 0; i < MAX_SLOTS; ++i)
	{
		m_reloadTotal[i] = 0;
		m_reloadLastRemain[i] = 0;
	}
	if (TheMouse)
		m_mousePos = TheMouse->getMouseStatus()->pos;
	m_aim = *obj->getPosition();
	updateAim();

	if (TheTacticalView)
	{
		// 10% more height than the (already raised) max zoom, so long range guns (Inferno...) can see their targets
		m_savedMaxCameraHeight = TheTacticalView->getMaxHeightAboveGround();
		m_savedCameraHeight = TheTacticalView->getHeightAboveGround();
		TheTacticalView->setMaxHeightAboveGround( m_savedMaxCameraHeight * 1.10f );
		TheTacticalView->setHeightAboveGround( m_savedMaxCameraHeight * 1.10f );
		Coord3D p = *obj->getPosition();
		TheTacticalView->lookAt( &p );
	}

	TheInGameUI->message( UnicodeString(L"Direct control ON: WASD drive, mouse aim, LMB fire, V camera, ` to exit.") );
	sendState(TRUE);
}

//-------------------------------------------------------------------------------------------------
void DirectControlTranslator::leave(Bool vehicleLost)
{
	if (!m_active)
		return;

	m_active = FALSE;
	m_forward = m_back = m_left = m_right = m_fire = FALSE;
	if (!vehicleLost)
		sendState(TRUE);	// flags == 0 -> logic gives the unit back to its AI
#if RTS_ZEROHOUR
	if (Object *me = TheGameLogic->findObjectByID( m_objectID ))
		if (Drawable *d = me->getDrawable())
			d->setRenderInterpolation( FALSE );
#endif
	m_objectID = INVALID_ID;
	m_targetID = INVALID_ID;

	setChaseCamera(FALSE, nullptr);
	if (TheTacticalView && m_savedMaxCameraHeight > 0.0f)
	{
		TheTacticalView->setMaxHeightAboveGround( m_savedMaxCameraHeight );
		TheTacticalView->setHeightAboveGround( m_savedCameraHeight );
		m_savedMaxCameraHeight = 0.0f;
	}

	TheInGameUI->message( vehicleLost ? UnicodeString(L"Direct control OFF: vehicle lost.")
	                                  : UnicodeString(L"Direct control OFF.") );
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

			if (key == KEY_CAPS)
			{
				m_capsDown = isPressed;
				break;
			}
			if (key == KEY_1 && m_capsDown)
			{
				if (isPressed && !isRepeat)
					toggleTestCheats();
				return DESTROY_MESSAGE;	// don't select control group 1
			}

			if (key == KEY_TICK)
			{
				if (isPressed && !isRepeat)
				{
					if (m_active)
						leave(FALSE);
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
						leave(FALSE);
					return DESTROY_MESSAGE;
				case KEY_V:
					if (isPressed && !isRepeat)
						setChaseCamera( !m_chaseCam, TheGameLogic->findObjectByID( m_objectID ) );
					return DESTROY_MESSAGE;
				default:
					return KEEP_MESSAGE;	// all other hotkeys keep working (selection ones are filtered later)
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
				leave(TRUE);	// our ride is gone
				break;
			}

			keepCameraAndSelection( obj );
			updateAim();
			sendState(FALSE);
			break;
		}

		default:
			break;
	}

	return KEEP_MESSAGE;
}

//-------------------------------------------------------------------------------------------------
GameMessageDisposition DirectControlMetaFilter::translateGameMessage(const GameMessage *msg)
{
	if (TheDirectControl == nullptr || !TheDirectControl->isActive())
		return KEEP_MESSAGE;

	Int t = (Int)msg->getType();

	if (t >= GameMessage::MSG_META_SELECT_TEAM0 && t <= GameMessage::MSG_META_VIEW_TEAM9)
		return DESTROY_MESSAGE;	// control groups: select / add / jump camera

	switch (msg->getType())
	{
		case GameMessage::MSG_META_SELECT_MATCHING_UNITS:
		case GameMessage::MSG_META_SELECT_NEXT_UNIT:
		case GameMessage::MSG_META_SELECT_PREV_UNIT:
		case GameMessage::MSG_META_SELECT_NEXT_WORKER:
		case GameMessage::MSG_META_SELECT_PREV_WORKER:
		case GameMessage::MSG_META_SELECT_NEXT_IDLE_WORKER:
		case GameMessage::MSG_META_VIEW_COMMAND_CENTER:
		case GameMessage::MSG_META_VIEW_LAST_RADAR_EVENT:
		case GameMessage::MSG_META_SELECT_HERO:
		case GameMessage::MSG_META_SELECT_ALL:
		case GameMessage::MSG_META_SELECT_ALL_AIRCRAFT:
		case GameMessage::MSG_META_SCATTER:
		case GameMessage::MSG_META_STOP:
		case GameMessage::MSG_META_DEPLOY:
			return DESTROY_MESSAGE;
		default:
			break;
	}
	return KEEP_MESSAGE;
}

//=================================================================================================
// HUD
//=================================================================================================

//-------------------------------------------------------------------------------------------------
void DirectControlTranslator::drawRing(const Coord3D &center, Real radius, UnsignedInt color)
{
	const Int SEGMENTS = 72;
	ICoord2D prev, cur;
	Bool prevOk = FALSE;

	for (Int i = 0; i <= SEGMENTS; ++i)
	{
		Real a = (2.0f * PI * i) / SEGMENTS;
		Coord3D p;
		p.x = center.x + Cos(a) * radius;
		p.y = center.y + Sin(a) * radius;
		p.z = TheTerrainLogic->getGroundHeight(p.x, p.y) + 1.0f;
		Bool ok = TheTacticalView->worldToScreen( &p, &cur );
		if (ok && prevOk)
			TheDisplay->drawLine( prev.x, prev.y, cur.x, cur.y, 1.5f, color );
		prev = cur;
		prevOk = ok;
	}
}

//-------------------------------------------------------------------------------------------------
void DirectControlTranslator::drawText(Int index, const UnicodeString &text, Int x, Int y, UnsignedInt color, Bool centered)
{
	if (index < 0 || index >= MAX_TEXTS || TheDisplayStringManager == nullptr || TheFontLibrary == nullptr)
		return;

	if (m_texts[index] == nullptr)
	{
		m_texts[index] = TheDisplayStringManager->newDisplayString();
		if (m_texts[index] == nullptr)
			return;
		AsciiString fontName = "Arial";
		Int fontSize = 12;
		Bool bold = TRUE;
		if (TheGlobalLanguageData && TheGlobalLanguageData->m_drawableCaptionFont.name.isNotEmpty())
		{
			fontName = TheGlobalLanguageData->m_drawableCaptionFont.name;
			fontSize = TheGlobalLanguageData->m_drawableCaptionFont.size;
		}
		m_texts[index]->setFont( TheFontLibrary->getFont( fontName, fontSize, bold ) );
	}

	DisplayString *ds = m_texts[index];
	ds->setText( text );
	if (centered)
	{
		Int w = 0, h = 0;
		ds->getSize( &w, &h );
		x -= w / 2;
	}
	ds->draw( x, y, color, GameMakeColor(0, 0, 0, 200) );
}

//-------------------------------------------------------------------------------------------------
void DirectControlTranslator::drawHUD()
{
	if (!m_active || TheDisplay == nullptr || TheTacticalView == nullptr || TheGameLogic == nullptr)
		return;

	Object *obj = TheGameLogic->findObjectByID( m_objectID );
	if (obj == nullptr || obj->isEffectivelyDead())
		return;

	// rings follow the smoothed (rendered) vehicle position
	Coord3D smoothPos = *obj->getPosition();
#if RTS_ZEROHOUR
	if (Drawable *d = obj->getDrawable())
		d->getInterpolatedPosition(&smoothPos, nullptr);
#endif
	const Coord3D *pos = &smoothPos;
	Object *target = (m_targetID != INVALID_ID) ? TheGameLogic->findObjectByID( m_targetID ) : nullptr;
	if (target && target->isEffectivelyDead())
		target = nullptr;
	Coord3D aimPos = target ? *target->getPosition() : m_aim;
	Real dx = aimPos.x - pos->x;
	Real dy = aimPos.y - pos->y;
	Real dist = WWMath::Sqrt(dx*dx + dy*dy);

	const UnsignedInt WHITE  = GameMakeColor(255, 255, 255, 150);
	const UnsignedInt RED    = GameMakeColor(255,  60,  60, 170);
	const UnsignedInt GREEN  = GameMakeColor( 70, 255,  70, 230);
	const UnsignedInt YELLOW = GameMakeColor(255, 210,  40, 230);
	const UnsignedInt REDX   = GameMakeColor(255,  60,  60, 230);

	Bool anyInRange = FALSE, anyReady = FALSE, allTooClose = TRUE, anyWeapon = FALSE;
	Real lastMax = -1.0f, lastMin = -1.0f;
	UnsignedInt now = TheGameLogic->getFrame();

	Int slot;
	Int barRow = 0;
	const Int BAR_W = 180, BAR_H = 8, ROW_H = 22;
	Int screenW = (Int)TheDisplay->getWidth();
	Int screenH = (Int)TheDisplay->getHeight();
	Int barX = screenW / 2 - BAR_W / 2;
	Int barY0 = (Int)(screenH * 0.70f) - WEAPONSLOT_COUNT * ROW_H;

	for (slot = 0; slot < WEAPONSLOT_COUNT && slot < MAX_SLOTS; ++slot)
	{
		Weapon *w = obj->getWeaponInWeaponSlot( (WeaponSlotType)slot );
		if (w == nullptr)
			continue;
		anyWeapon = TRUE;

		// ---- range rings (skip duplicates, e.g. two identical guns)
		Real maxR = w->getAttackRange( obj );
		Real minR = w->getTemplate()->getMinimumAttackRange();
		if (maxR != lastMax)
			drawRing( *pos, maxR, WHITE );
		if (minR > 0.0f && minR != lastMin)
			drawRing( *pos, minR, RED );
		lastMax = maxR;
		lastMin = minR;

		// ---- crosshair state
		Bool canHitTarget = target && w->estimateWeaponDamage( obj, target ) > 0.0f;
		Bool inRange;
		if (canHitTarget)
			inRange = w->isWithinAttackRange( obj, target );
		else
			inRange = (w->getAntiMask() & WEAPON_ANTI_GROUND) != 0 && dist >= minR && dist <= maxR;
		Bool ready = (w->getStatus() == READY_TO_FIRE);
		if (inRange) anyInRange = TRUE;
		if (inRange && ready) anyReady = TRUE;
		if (dist >= minR) allTooClose = FALSE;

		// ---- reload bar
		UnsignedInt next = w->getPossibleNextShotFrame();
		UnsignedInt remain = (!ready && next > now) ? next - now : 0;
		if (remain > m_reloadLastRemain[slot])
			m_reloadTotal[slot] = remain;	// a new reload just started
		m_reloadLastRemain[slot] = remain;
		Real fill = 1.0f;
		if (remain > 0 && m_reloadTotal[slot] > 0)
			fill = 1.0f - (Real)remain / (Real)m_reloadTotal[slot];

		Int y = barY0 + barRow * ROW_H;
		TheDisplay->drawFillRect( barX - 1, y - 1, BAR_W + 2, BAR_H + 2, GameMakeColor(0, 0, 0, 160) );
		TheDisplay->drawFillRect( barX, y, (Int)(BAR_W * fill), BAR_H, ready ? GREEN : YELLOW );
		TheDisplay->drawOpenRect( barX - 1, y - 1, BAR_W + 2, BAR_H + 2, 1.0f, WHITE );

		UnicodeString label;
		label.translate( w->getName() );
		if (w->getClipSize() > 0)
		{
			UnicodeString ammo;
			ammo.format( L"  %d/%d", (Int)w->getRemainingAmmo(), w->getClipSize() );
			label.concat( ammo );
		}
		drawText( barRow, label, barX + BAR_W + 8, y - 4, WHITE, FALSE );
		++barRow;
	}

	// ---- crosshair at the cursor
	UnsignedInt col = !anyWeapon ? WHITE : (anyReady ? GREEN : (anyInRange ? YELLOW : REDX));
	Int cx = m_mousePos.x, cy = m_mousePos.y;
	const Int R = 14;
	const Int SEG = 16;
	Int i;
	for (i = 0; i < SEG; ++i)
	{
		Real a0 = (2.0f * PI * i) / SEG, a1 = (2.0f * PI * (i + 1)) / SEG;
		TheDisplay->drawLine( cx + (Int)(Cos(a0) * R), cy + (Int)(Sin(a0) * R),
		                      cx + (Int)(Cos(a1) * R), cy + (Int)(Sin(a1) * R), 2.0f, col );
	}
	TheDisplay->drawLine( cx - R - 6, cy, cx - R + 4, cy, 2.0f, col );
	TheDisplay->drawLine( cx + R - 4, cy, cx + R + 6, cy, 2.0f, col );
	TheDisplay->drawLine( cx, cy - R - 6, cx, cy - R + 4, 2.0f, col );
	TheDisplay->drawLine( cx, cy + R - 4, cx, cy + R + 6, 2.0f, col );

	// locked onto a unit: square brackets around the crosshair
	if (target)
	{
		const Int B = R + 9, L = 6;
		TheDisplay->drawLine( cx - B, cy - B, cx - B + L, cy - B, 2.0f, WHITE );
		TheDisplay->drawLine( cx - B, cy - B, cx - B, cy - B + L, 2.0f, WHITE );
		TheDisplay->drawLine( cx + B, cy - B, cx + B - L, cy - B, 2.0f, WHITE );
		TheDisplay->drawLine( cx + B, cy - B, cx + B, cy - B + L, 2.0f, WHITE );
		TheDisplay->drawLine( cx - B, cy + B, cx - B + L, cy + B, 2.0f, WHITE );
		TheDisplay->drawLine( cx - B, cy + B, cx - B, cy + B - L, 2.0f, WHITE );
		TheDisplay->drawLine( cx + B, cy + B, cx + B - L, cy + B, 2.0f, WHITE );
		TheDisplay->drawLine( cx + B, cy + B, cx + B, cy + B - L, 2.0f, WHITE );
	}

	if (anyWeapon && !anyInRange)
		drawText( MAX_TEXTS - 1, allTooClose ? UnicodeString(L"TOO CLOSE") : UnicodeString(L"OUT OF RANGE"),
		          cx, cy + R + 10, REDX, TRUE );
}
