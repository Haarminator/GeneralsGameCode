/*
**	Command & Conquer Generals Zero Hour(tm)
**	Direct (WASD) control translator.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
*/

// Press ` (the key under Esc) with a single vehicle selected to drive it yourself:
// W/S - forward / brake (reverse if the vehicle can), A/D - turn,
// turretless vehicles swing towards the mouse while firing (unless you steer yourself),
// mouse - aim, hold left mouse button - fire every loaded weapon. Press ` again (or Esc) to leave.
// V toggles a chase camera behind the vehicle.
// Hold Caps Lock and press 1 to toggle instant + free building (singleplayer test helper).

#pragma once

#include "Common/MessageStream.h"
#include "Common/GameType.h"

class DisplayString;
class Object;

enum DirectControlFlags
{
	DIRECTCONTROL_ACTIVE	= 0x01,
	DIRECTCONTROL_FORWARD	= 0x02,
	DIRECTCONTROL_BACK		= 0x04,
	DIRECTCONTROL_LEFT		= 0x08,
	DIRECTCONTROL_RIGHT		= 0x10,
	DIRECTCONTROL_FIRE		= 0x20
};

class DirectControlTranslator : public GameMessageTranslator
{
public:
	DirectControlTranslator();
	virtual ~DirectControlTranslator() override;
	virtual GameMessageDisposition translateGameMessage(const GameMessage *msg) override;

	Bool isActive() const { return m_active; }
	void drawHUD();		///< called from InGameUI::postDraw

private:
	enum { MAX_SLOTS = 3, MAX_TEXTS = 6 };

	void tryEnter();
	void leave(Bool vehicleLost);
	void sendState(Bool force);
	Int buildFlags() const;
	void updateAim();
	void keepCameraAndSelection(Object *obj);
	void toggleTestCheats();
	void setChaseCamera(Bool on, Object *obj);
	void drawRing(const Coord3D &center, Real radius, UnsignedInt color);
	void drawText(Int index, const UnicodeString &text, Int x, Int y, UnsignedInt color, Bool centered);

	Bool			m_active;
	ObjectID	m_objectID;
	Bool			m_forward, m_back, m_left, m_right, m_fire;
	ICoord2D	m_mousePos;
	Coord3D		m_aim;
	ObjectID	m_targetID;
	Int				m_lastSentFlags;
	Coord3D		m_lastSentAim;
	ObjectID	m_lastSentTargetID;
	UnsignedInt	m_lastSentFrame;

	// reload bar bookkeeping (client side only)
	UnsignedInt	m_reloadTotal[MAX_SLOTS];
	UnsignedInt	m_reloadLastRemain[MAX_SLOTS];

	DisplayString *m_texts[MAX_TEXTS];

	// camera
	Real			m_savedMaxCameraHeight;
	Real			m_savedCameraHeight;

	// chase camera (behind and above the vehicle), toggled with V
	Bool			m_chaseCam;
	Real			m_chaseSavedAngle;
	Real			m_chaseSavedPitch;
	Real			m_chaseSavedHeight;

	Bool			m_capsDown;	///< Caps Lock held (Caps+1 = instant & free build for testing)
};

/// Runs right after the MetaEventTranslator: eats hotkeys that would change the selection
/// or yank the camera away while we are driving.
class DirectControlMetaFilter : public GameMessageTranslator
{
public:
	virtual GameMessageDisposition translateGameMessage(const GameMessage *msg) override;
};

extern DirectControlTranslator *TheDirectControl;
