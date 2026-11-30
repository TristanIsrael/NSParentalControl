/*
 * NS Parental Control
 * Copyright (C) 2025 Tristan Israël
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "i18n.h"

namespace alefbet::pctrl::i18n {

/*! @brief French notification strings (keys are the English source strings). */
const StringMap& french() {
    static const StringMap table = {
        {"Parental Control", "Contrôle parental"},
        {"Parental control enabled", "Contrôle parental activé"},
        {"%s left", "Il reste %s"},
        {"This game is not allowed", "Ce jeu n'est pas autorisé"},
        {"%s settings updated remotely", "Réglages de %s mis à jour à distance"},
        {"Parental control settings updated remotely", "Réglages du contrôle parental mis à jour à distance"},
        {"Extra play time granted: %s", "Temps de jeu supplémentaire accordé : %s"},
        {"Extra time requested - waiting for a parent", "Temps supplémentaire demandé - en attente d'un parent"},
        {"Extra time request dismissed", "Demande de temps supplémentaire refusée"},
        {"h", "h"},
        {"mn", " min"}
    };

    return table;
}

}
