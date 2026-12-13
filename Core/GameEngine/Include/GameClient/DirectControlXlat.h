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
// mouse - aim the turret, hold left mouse button - fire. Press ` again (or Esc) to leave.

#pragma once

#include "Common/MessageStream.h"
#include "Common/GameType.h"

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

private:
	void tryEnter();
	void leave();
	void sendState(Bool force);
	Int buildFlags() const;
	void updateAim();

	Bool			m_active;
	ObjectID	m_objectID;
	Bool			m_forward, m_back, m_left, m_right, m_fire;
	ICoord2D	m_mousePos;
	Coord3D		m_aim;
	ObjectID	m_targetID;
	ObjectID	m_lastSentTargetID;
	Int				m_lastSentFlags;
	Coord3D		m_lastSentAim;
	UnsignedInt	m_lastSentFrame;
};
