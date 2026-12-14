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

// FILE: GlobalCampaign.h /////////////////////////////////////////////////////////////////////////
// Desc: Turn based "global map" campaign. Regions of Europe are owned by the three factions,
//       army tokens move between regions, and an attack on an enemy region is fought as a
//       regular skirmish battle. The screen is built in code, so it needs no .wnd file.
///////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

/// Name under which the campaign screen is pushed on the shell stack (no such file exists on disk).
#define GLOBAL_CAMPAIGN_LAYOUT "Menus/GlobalCampaign.wnd"

/// Pushes the global campaign screen on the shell.
void GlobalCampaignOpen();

/// Called by the score screen after a skirmish. Does nothing unless the battle was started by the campaign.
void GlobalCampaignOnBattleEnded( Bool localPlayerWon );
