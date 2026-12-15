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

// FILE: TestCheatXlat.h //////////////////////////////////////////////////////////////////////////
// Desc: Caps+1 toggles instant and free building, production and research for the local player.
//       Singleplayer and skirmish only. Same key as in the direct control branch; when the two
//       branches are merged, keep only one of the two Caps+1 handlers.
///////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include "Common/MessageStream.h"

class TestCheatTranslator : public GameMessageTranslator
{
public:
	TestCheatTranslator();
	virtual ~TestCheatTranslator() override;

	virtual GameMessageDisposition translateGameMessage(const GameMessage *msg) override;

private:
	Bool m_capsDown;
};
