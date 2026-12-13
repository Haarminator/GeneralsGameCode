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
// mouse - aim, hold left mouse button - fire; 1/2/3 pick a weapon, 4 = all weapons. Press ` again (or Esc) to leave.
// V toggles a chase camera behind the vehicle.
// Hold Caps Lock and press 1 to toggle instant + free building (singleplayer test helper).

#pragma once

#include "Common/MessageStream.h"
#include "Common/GameType.h"

class DisplayString;
class Object;
class Weapon;

/// Tunables, read from DirectControl.ini in the user data folder every time direct control starts.
struct DirectControlSettings
{
	// camera
	Real directControlExtraHeight;	///< max zoom height multiplier while driving
	Real chasePitchDeg;
	Real chaseHeight;								///< share of the max zoom height
	Real chaseLead;									///< look this far ahead of the vehicle
	Real chaseTurnRate;							///< share of the remaining turn per frame
	Bool hideControlBar;

	// HUD
	Bool showRangeRings;
	Bool showWeaponList;						///< old style bars with weapon names
	Int  crosshairSize;
	Int  arcRadius;
	Real arcSpanDeg;
	Int  arcThickness;
	Real smallArcSpanDeg;
	Int  smallArcThickness;
	Int  arcGap;										///< gap between the big and the small arcs
	Int  arcBackAlpha;
	Int  defaultWeaponMode;					///< 1..3 = that weapon, 4 = everything

	void setDefaults();
};

enum DirectControlFlags
{
	DIRECTCONTROL_ACTIVE	= 0x01,
	DIRECTCONTROL_FORWARD	= 0x02,
	DIRECTCONTROL_BACK		= 0x04,
	DIRECTCONTROL_LEFT		= 0x08,
	DIRECTCONTROL_RIGHT		= 0x10,
	DIRECTCONTROL_FIRE		= 0x20,
	DIRECTCONTROL_WEAPON_SHIFT = 6,			///< bits 6..8: 0 = all weapons, 1..3 = Nth weapon in the HUD list
	DIRECTCONTROL_WEAPON_MASK  = 0x1C0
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
	enum { MAX_SLOTS = 6, MAX_TEXTS = 12 };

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
	void drawArc(Int cx, Int cy, Int radius, Real centerDeg, Real spanDeg, Real fill, Bool fillFromBottom,
	             Int thickness, UnsignedInt color, UnsignedInt backColor);
	Int  collectWeapons(Object *obj, Weapon **weapons, Object **owners, Int maxCount);
	Real reloadFill(Int index, Weapon *w, UnsignedInt now);
	void loadSettings();
	void setControlBarHidden(Bool hide);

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

	DirectControlSettings m_settings;
	Bool			m_controlBarWasHidden;
	Bool			m_controlBarHiddenByUs;

	Int				m_weaponMode;		///< 0 = all, 1..3 = selected weapon
	void selectWeapon(Int mode);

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
