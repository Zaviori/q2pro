#include "../g_local.h"
#include "../acesrc/acebot.h"
#include "botlib.h"

// Smarter weapon + item choices
void BOTLIB_SmartWeaponSelection(edict_t *self)
{
	// Let bots adjust its own skill
	// Skill helps dictate the weapon and item the bot will pick
	int weapon_skill_choice = 0;

	if (bot_skill_threshold->value > 0)
		weapon_skill_choice = BOTLIB_AutoAdjustSkill(self);
	else
		self->bot.skill.overall = bot_skill->value;

	// Allowed weapons: ALL
	// Allowed items: ALL 
	if (weapon_skill_choice == 0)
	{
		int weaponchoice = 0; // Weapon choice
		int highchoice = rand() % 10; // 0..9
		if (highchoice < 7) // 70% chance of ONLY primary weapon
			weaponchoice = rand() % 5;
		else // 30% chance of ANY weapon (including akimbos and knives)
			weaponchoice = rand() % 7;
		int itemchoice;
		switch (weaponchoice)
		{
		case 0:
			ACEAI_Cmd_Choose_Weapon_Num(self, MP5_NUM); // MP5
			itemchoice = rand() % 5;
			if (itemchoice == 0)
				ACEAI_Cmd_Choose_Item_Num(self, SIL_NUM); // Silencer
			else if (itemchoice == 1)
				ACEAI_Cmd_Choose_Item_Num(self, BAND_NUM); // Bandolier
			else if (itemchoice == 2)
				ACEAI_Cmd_Choose_Item_Num(self, KEV_NUM); // Kevlar Vest
			else if (itemchoice == 3)
				ACEAI_Cmd_Choose_Item_Num(self, LASER_NUM); // Laser
			else
				ACEAI_Cmd_Choose_Item_Num(self, HELM_NUM); // Helmet
			break;

		case 1:
			ACEAI_Cmd_Choose_Weapon_Num(self, M4_NUM); // M4
			itemchoice = rand() % 4;
			if (itemchoice == 0)
				ACEAI_Cmd_Choose_Item_Num(self, KEV_NUM); // Kevlar Vest
			else if (itemchoice == 1)
				ACEAI_Cmd_Choose_Item_Num(self, BAND_NUM); // Bandolier
			else if (itemchoice == 2)
				ACEAI_Cmd_Choose_Item_Num(self, LASER_NUM); // Laser
			else
				ACEAI_Cmd_Choose_Item_Num(self, HELM_NUM); // Helmet
			break;

		case 2:
			ACEAI_Cmd_Choose_Weapon_Num(self, M3_NUM); // M3
			itemchoice = rand() % 4;
			if (itemchoice == 0)
				ACEAI_Cmd_Choose_Item_Num(self, BAND_NUM); // Bandolier
			else if (itemchoice == 1)
				ACEAI_Cmd_Choose_Item_Num(self, SLIP_NUM); // Slippers
			else if (itemchoice == 2)
				ACEAI_Cmd_Choose_Item_Num(self, KEV_NUM); // Kevlar Vest
			else
				ACEAI_Cmd_Choose_Item_Num(self, HELM_NUM); // Helmet
			break;

		case 3:
			ACEAI_Cmd_Choose_Weapon_Num(self, HC_NUM); // HC
			itemchoice = rand() % 4;
			if (itemchoice == 0)
				ACEAI_Cmd_Choose_Item_Num(self, SLIP_NUM); // Slippers
			else if (itemchoice == 1)
				ACEAI_Cmd_Choose_Item_Num(self, BAND_NUM); // Bandolier
			else if (itemchoice == 2)
				ACEAI_Cmd_Choose_Item_Num(self, KEV_NUM); // Kevlar Vest
			else
				ACEAI_Cmd_Choose_Item_Num(self, HELM_NUM); // Helmet
			break;

		case 4:
			ACEAI_Cmd_Choose_Weapon_Num(self, SNIPER_NUM); // SSG
			itemchoice = rand() % 4;
			if (itemchoice == 0)
				ACEAI_Cmd_Choose_Item_Num(self, SIL_NUM); // Silencer
			else if (itemchoice == 1)
				ACEAI_Cmd_Choose_Item_Num(self, BAND_NUM); // Bandolier
			else if (itemchoice == 2)
				ACEAI_Cmd_Choose_Item_Num(self, KEV_NUM); // Kevlar Vest
			else
				ACEAI_Cmd_Choose_Item_Num(self, HELM_NUM); // Helmet
			break;

		case 5:
			ACEAI_Cmd_Choose_Weapon_Num(self, DUAL_NUM); // Dual MK23
			itemchoice = rand() % 3;
			if (itemchoice == 0)
				ACEAI_Cmd_Choose_Item_Num(self, BAND_NUM); // Bandolier
			else if (itemchoice == 1)
				ACEAI_Cmd_Choose_Item_Num(self, KEV_NUM); // Kevlar Vest
			else
				ACEAI_Cmd_Choose_Item_Num(self, HELM_NUM); // Helmet
			break;

		case 6:
			ACEAI_Cmd_Choose_Weapon_Num(self, KNIFE_NUM); // Knives
			itemchoice = rand() % 3;
			if (itemchoice == 0)
				ACEAI_Cmd_Choose_Item_Num(self, BAND_NUM); // Bandolier
			else if (itemchoice == 1)
				ACEAI_Cmd_Choose_Item_Num(self, KEV_NUM); // Kevlar Vest
			else
				ACEAI_Cmd_Choose_Item_Num(self, HELM_NUM); // Helmet
			break;

		default:
			ACEAI_Cmd_Choose_Weapon_Num(self, 0);  // Random allowed.
			break;
		}
	}


	// Allowed weapons: MP5, M4, M3, Sniper
	// Allowed items: ALL 
	else if (weapon_skill_choice == 1)
	{
		int weaponchoice = rand() % 4; // MP5, M4, M3, Sniper
		int itemchoice;
		switch (weaponchoice)
		{
		case 0:
			ACEAI_Cmd_Choose_Weapon_Num(self, MP5_NUM); // MP5
			itemchoice = rand() % 5;
			if (itemchoice == 0)
				ACEAI_Cmd_Choose_Item_Num(self, SIL_NUM); // Silencer
			else if (itemchoice == 1)
				ACEAI_Cmd_Choose_Item_Num(self, BAND_NUM); // Bandolier
			else if (itemchoice == 2)
				ACEAI_Cmd_Choose_Item_Num(self, KEV_NUM); // Kevlar Vest
			else if (itemchoice == 3)
				ACEAI_Cmd_Choose_Item_Num(self, LASER_NUM); // Laser
			else
				ACEAI_Cmd_Choose_Item_Num(self, HELM_NUM); // Helmet
			break;

		case 1:
			ACEAI_Cmd_Choose_Weapon_Num(self, M4_NUM); // M4
			itemchoice = rand() % 4;
			if (itemchoice == 0)
				ACEAI_Cmd_Choose_Item_Num(self, KEV_NUM); // Kevlar Vest
			else if (itemchoice == 1)
				ACEAI_Cmd_Choose_Item_Num(self, BAND_NUM); // Bandolier
			else if (itemchoice == 2)
				ACEAI_Cmd_Choose_Item_Num(self, LASER_NUM); // Laser
			else
				ACEAI_Cmd_Choose_Item_Num(self, HELM_NUM); // Helmet
			break;

		case 2:
			ACEAI_Cmd_Choose_Weapon_Num(self, M3_NUM); // M3
			itemchoice = rand() % 4;
			if (itemchoice == 0)
				ACEAI_Cmd_Choose_Item_Num(self, BAND_NUM); // Bandolier
			else if (itemchoice == 1)
				ACEAI_Cmd_Choose_Item_Num(self, SLIP_NUM); // Slippers
			else if (itemchoice == 2)
				ACEAI_Cmd_Choose_Item_Num(self, KEV_NUM); // Kevlar Vest
			else
				ACEAI_Cmd_Choose_Item_Num(self, HELM_NUM); // Helmet
			break;

		case 3:
			ACEAI_Cmd_Choose_Weapon_Num(self, SNIPER_NUM); // SSG
			itemchoice = rand() % 4;
			if (itemchoice == 0)
				ACEAI_Cmd_Choose_Item_Num(self, SIL_NUM); // Silencer
			else if (itemchoice == 1)
				ACEAI_Cmd_Choose_Item_Num(self, BAND_NUM); // Bandolier
			else if (itemchoice == 2)
				ACEAI_Cmd_Choose_Item_Num(self, KEV_NUM); // Kevlar Vest
			else
				ACEAI_Cmd_Choose_Item_Num(self, HELM_NUM); // Helmet
			break;

		default:
			ACEAI_Cmd_Choose_Weapon_Num(self, 0);  // Random allowed.
			break;
		}
	}

	// Allowed weapons: MP5, M4, Sniper
	// Allowed items: Kevlar Vest, Laser
	else if (weapon_skill_choice == 2)
	{
		int weaponchoice = rand() % 3; // MP5, M4, M3, Sniper
		int itemchoice;
		switch (weaponchoice)
		{
		case 0:
			ACEAI_Cmd_Choose_Weapon_Num(self, MP5_NUM); // MP5
			itemchoice = rand() % 2;
			if (itemchoice == 0)
				ACEAI_Cmd_Choose_Item_Num(self, KEV_NUM); // Kevlar Vest
			else
				ACEAI_Cmd_Choose_Item_Num(self, LASER_NUM); // Laser
			break;

		case 1:
			ACEAI_Cmd_Choose_Weapon_Num(self, M4_NUM); // M4
			itemchoice = rand() % 2;
			if (itemchoice == 0)
				ACEAI_Cmd_Choose_Item_Num(self, KEV_NUM); // Kevlar Vest
			else
				ACEAI_Cmd_Choose_Item_Num(self, LASER_NUM); // Laser
			break;

		case 2:
			ACEAI_Cmd_Choose_Weapon_Num(self, SNIPER_NUM); // SSG
			ACEAI_Cmd_Choose_Item_Num(self, KEV_NUM); // Kevlar Vest
			break;

		default:
			ACEAI_Cmd_Choose_Weapon_Num(self, SNIPER_NUM); // SSG
			ACEAI_Cmd_Choose_Item_Num(self, KEV_NUM); // Kevlar Vest
			break;
		}
	}


	//Com_Printf("%s %s wep:%s item:%s\n", __func__, self->client->pers.netname, self->client->pers.chosenWeapon, self->client->pers.chosenItem);

	//self->weaponchoice = 8; // Knife
	//self->equipchoice = 12; // Bandolier

	// Force bots use grenades only
	//ACEAI_Cmd_Choose_Weapon_Num(self, KNIFE_NUM); // Knives
	//ACEAI_Cmd_Choose_Item_Num(self, BAND_NUM); // Bandolier

	//ACEAI_Cmd_Choose_Item_Num(self, LASER_NUM); // Laser
	//self->client->pers.chosenItem = FindItemByNum(LASER_NUM);
	//self->client->inventory[ITEM_INDEX(GET_ITEM(LASER_NUM))] = 1;

	//ACEAI_Cmd_Choose_Weapon_Num(self, HC_NUM);
	//ACEAI_Cmd_Choose_Item_Num(self, BAND_NUM); // Bandolier

	//ACEAI_Cmd_Choose_Weapon_Num(self, M3_NUM);
	//ACEAI_Cmd_Choose_Item_Num(self, KEV_NUM);

	//ACEAI_Cmd_Choose_Weapon_Num(self, MP5_NUM);
	//ACEAI_Cmd_Choose_Weapon_Num(self, DUAL_NUM);
	//ACEAI_Cmd_Choose_Weapon_Num(self, SNIPER_NUM);
	//ACEAI_Cmd_Choose_Item_Num(self, BAND_NUM); // Bandolier
	//ACEAI_Cmd_Choose_Item_Num(self, KEV_NUM);
}
// After any loadout choice: the skilled carry what the good players carry -
// over skill 7 an M4, an MP5 or a sniper rifle, over 5 always the vest
void BOTLIB_SkillLoadout(edict_t *self)
{
	float skill = BOTLIB_SkillLevel(self);
	if (skill > 7) {
		int w = self->client->pers.chosenWeapon ? self->client->pers.chosenWeapon->typeNum : 0;
		if (w != M4_NUM && w != MP5_NUM && w != SNIPER_NUM) {
			int good[3], n = 0;
			if (WPF_ALLOWED(M4_NUM)) good[n++] = M4_NUM;
			if (WPF_ALLOWED(MP5_NUM)) good[n++] = MP5_NUM;
			if (WPF_ALLOWED(SNIPER_NUM)) good[n++] = SNIPER_NUM;
			if (n)
				ACEAI_Cmd_Choose_Weapon_Num(self, good[rand() % n]);
		}
	}
	if (skill > 9) {
		// the best mostly with a rifle: a third of them with the sniper
		// rifle lost skill 10 its rounds against 7 (5-13; 20-14 with M4s
		// alone). "bot_sniper_top": the share of the sniper rifle at 10
		float share = gi.cvar("bot_sniper_top", "0.1", 0)->value;
		int w = random() < share ? SNIPER_NUM : random() < 0.67f ? M4_NUM : MP5_NUM;
		if (!WPF_ALLOWED(w))
			w = WPF_ALLOWED(M4_NUM) ? M4_NUM : WPF_ALLOWED(MP5_NUM) ? MP5_NUM : SNIPER_NUM;
		if (WPF_ALLOWED(w))
			ACEAI_Cmd_Choose_Weapon_Num(self, w);
	}
	if (skill > 5 && ITF_ALLOWED(KEV_NUM))
		ACEAI_Cmd_Choose_Item_Num(self, KEV_NUM);
	if (getenv("DN_POS"))   // LOADOUT temporary
		gi.dprintf("LOADOUT %d c%d skill %.1f overall %.1f w %d item %d\n", (int)level.framenum, (int)(self - g_edicts), skill, self->bot.skill.overall,
			self->client->pers.chosenWeapon ? self->client->pers.chosenWeapon->typeNum : -1, self->client->pers.chosenItem ? self->client->pers.chosenItem->typeNum : -1);
}

// The whole choice, weapon and item, as a bot makes it on joining - and
// again for every bot when !botskill changes the skill (the choice is
// only made once: the bots kept their weapons after it)
/*
 * One sniper a team. Players in a 4 v 4 mostly have one rifle on each
 * side; the bots chose theirs alone, by skill (a tenth of them at 10), so
 * most bot teams had none, and a team with a player sniping could have
 * two or three. At LIGHTS, before the spawn, each team of bot_teamsniper_min
 * (4) or more is counted, players and bots alike: with none, a bot takes
 * the rifle (the chance bot_teamsniper, 1, each round - it keeps it, so
 * the team has one from then on); with more than one, bots give theirs
 * up until one is left - first the bots that were handed it here, back
 * to what they carried, and never a player's. So a player who picks the
 * rifle is the team's sniper from the next round, and one who puts it
 * down is replaced.
 */
static int sniper_was[MAX_CLIENTS + 1];     // what a bot handed the rifle here carried before

void BOTLIB_TeamSnipers(void)
{
	float p = gi.cvar("bot_teamsniper", "1", 0)->value;
	int min = (int)gi.cvar("bot_teamsniper_min", "4", 0)->value;
	if (p <= 0 || !teamplay->value || !WPF_ALLOWED(SNIPER_NUM))
		return;
	for (int team = TEAM1; team <= teamCount; team++) {
		edict_t *with[MAX_CLIENTS], *without[MAX_CLIENTS];
		int nw = 0, no = 0, n = 0, players = 0;
		for (int i = 1; i <= game.maxclients; i++) {
			edict_t *e = &g_edicts[i];
			if (!e->inuse || !e->client || e->client->resp.team != team || e->client->resp.subteam)
				continue;
			n++;
			qboolean sn = e->client->pers.chosenWeapon && e->client->pers.chosenWeapon->typeNum == SNIPER_NUM;
			if (!e->is_bot)
				players += sn;
			else if (sn)
				with[nw++] = e;
			else
				without[no++] = e;
		}
		if (n < min)
			continue;
		if (!players && !nw) {
			if (!no || random() >= p)
				continue;
			edict_t *e = without[rand() % no];
			sniper_was[e - g_edicts] = e->client->pers.chosenWeapon ? e->client->pers.chosenWeapon->typeNum : 0;
			ACEAI_Cmd_Choose_Weapon_Num(e, SNIPER_NUM);
			if (getenv("DN_POS"))   // TEAMSNIPER temporary
				gi.dprintf("TEAMSNIPER %d team %d c%d takes it (was %d)\n", (int)level.framenum, team, (int)(e - g_edicts), sniper_was[e - g_edicts]);
			continue;
		}
		// the ones handed it here go first
		for (int pass = 0; pass < 2; pass++)
			for (int k = 0; k < nw && players + nw > 1; k++) {
				edict_t *e = with[k];
				int was = sniper_was[e - g_edicts];
				if (!pass && !was)
					continue;
				if (!was || was == SNIPER_NUM || !WPF_ALLOWED(was))
					was = WPF_ALLOWED(M4_NUM) && (random() < 0.67f || !WPF_ALLOWED(MP5_NUM)) ? M4_NUM : MP5_NUM;
				if (!WPF_ALLOWED(was))
					continue;   // nothing else to carry
				ACEAI_Cmd_Choose_Weapon_Num(e, was);
				sniper_was[e - g_edicts] = 0;
				if (getenv("DN_POS"))   // TEAMSNIPER temporary
					gi.dprintf("TEAMSNIPER %d team %d c%d gives it up for %d (players with one %d)\n", (int)level.framenum, team, (int)(e - g_edicts), was, players);
				with[k--] = with[--nw];
			}
	}
}

void BOTLIB_ChooseLoadout(edict_t *ent)
{
	if (ent - g_edicts >= 1 && ent - g_edicts <= MAX_CLIENTS)
		sniper_was[ent - g_edicts] = 0;
	if (!bot_personality->value) {
		BOTLIB_SmartWeaponSelection(ent); // This is an excellent way to choose good weapon variety
	} else {
		// If using personalities, they have their own weapon/item preferences
		BOTLIB_BotPersonalityChooseWeapon(ent);
		if (item_kit_mode->value)
			BOTLIB_BotPersonalityChooseItemKit(ent);
		else
			BOTLIB_BotPersonalityChooseItem(ent);
	}
	BOTLIB_SkillLoadout(ent);
}
