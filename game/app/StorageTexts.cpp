#include "game/app/StorageTexts.h"
#include <cstdio>

static constexpr StorageTexts ENGLISH = {
    .cancel = "Cancel",
    .stop = "Stop",
    .play = "Play now",

    .looking = "Looking for the game’s files…",
    .list = "Reading the list of the game’s files…\n{0}",
    .start = "Downloading what the game needs to start\n{0}\nYou can stop: the download goes on at the next start.",
    .rest = "Downloading the whole game\n{0}\nYou can already play: the rest then comes while you play.",
    .amount = "{0} of {1}",
    .amountAndTime = "{0} of {1}, {2}/s, {3} left",
    .silent = "{0} of {1}. The server does not answer; it is asked again until it does.",
    .full = "{0} of {1}. The disk is full. Free {2} more: the download then goes on by itself.",

    .question = "Download the game from {0}?",
    .about = "The whole game takes {0}. This disk has room for {1}.{2}\n\nThe windows and buttons of the game come from this server too, and your computer runs them. Go on only if you know this server and trust it.",
    .limited = " The settings let the downloaded files take {0} at most.",
    .noRoomForAll = "\n\nThis disk has not enough room for the whole game.",
    .playFirst = "Play as soon as possible\n{0} to download now. The rest comes while you play, when it is needed.",
    .everythingFirst = "Download everything first\n{0} to download now. In the game there is nothing left to wait for.",
    .option = "Also download all the rest while I play",
    .plainTwo = "{0}\n\n{1}\n\nYES: {2}\n\nNO: {3}",
    .plainOne = "{0}\n\n{1}\n\nOK: {2}",

    .noFiles = "The game does not know where to get its files.\n\nOpen the file realmlist.wtf beside the program with Notepad, or make it, and write these two lines with the addresses your server gives:\n\nSET realmList \"address of the server\"\nSET storageAddress \"address of the files\"\n\nThen start the game again.\n\nThe folder of the program: {0}",
    .notOpened = "The files of the game cannot be had from {0}.\n\nCheck your Internet connection. If it works, check the address in the file realmlist.wtf beside the program, in this line:\n\nSET storageAddress \"{0}\"\n\nWhat went wrong: {1}",
    .noRoom = "There is not enough room on the disk. The game still needs {0} to start, and there is room for {1}.\n\nMake room, then start the game again. What was downloaded before is kept.",
    .offline = "The server of the game’s files does not answer.\n\nThe game starts with the files that are here. What was never downloaded is missing until the server answers again, and changes the server made since are not here.",
    .missing = "Some files could not be downloaded: {0}.\n\nThe game starts without them, and asks for them again when it needs them.",

    .silentLoading = "The server of the game’s files does not answer. The game goes on by itself when it does. Press Escape to go back to your characters.",
    .silentInPlay = "The server of the game’s files does not answer. Some things around you may be missing until it does; they then come by themselves.",
    .fullLoading = "The disk is full: the game has no room for the files of this place. Free some room, and it goes on by itself. Press Escape to go back to your characters.",
    .fullInPlay = "The disk is full: the game has no room for more of its files. Some things around you may be missing until you free some room; they then come by themselves.",
    .leaving = "Going back to your characters. This can take a few seconds.",

    .megabytes = "{0} MB",
    .gigabytes = "{0} GB",
    .point = '.',
    .seconds = "less than a minute",
    .minutes = "about {0} min",
    .hours = "about {0} h {1} min",
};

static constexpr StorageTexts FRENCH = {
    .cancel = "Annuler",
    .stop = "Arrêter",
    .play = "Jouer",

    .looking = "Recherche des fichiers du jeu…",
    .list = "Lecture de la liste des fichiers du jeu…\n{0}",
    .start = "Téléchargement de ce qu’il faut pour démarrer\n{0}\nVous pouvez arrêter : la suite viendra au prochain démarrage.",
    .rest = "Téléchargement du jeu entier\n{0}\nVous pouvez déjà jouer : le reste viendra pendant la partie.",
    .amount = "{0} sur {1}",
    .amountAndTime = "{0} sur {1}, {2}/s, encore {3}",
    .silent = "{0} sur {1}. Le serveur ne répond pas ; de nouveaux essais sont faits jusqu’à ce qu’il réponde.",
    .full = "{0} sur {1}. Le disque est plein. Libérez encore {2} : le téléchargement reprendra tout seul.",

    .question = "Télécharger le jeu depuis {0} ?",
    .about = "Le jeu entier prend {0}. Ce disque a de la place pour {1}.{2}\n\nLes fenêtres et les boutons du jeu viennent aussi de ce serveur, et votre ordinateur les exécute. Continuez seulement si vous connaissez ce serveur et lui faites confiance.",
    .limited = " Les réglages laissent {0} au plus aux fichiers téléchargés.",
    .noRoomForAll = "\n\nCe disque n’a pas assez de place pour le jeu entier.",
    .playFirst = "Jouer dès que possible\n{0} à télécharger maintenant. Le reste vient pendant la partie, quand il faut.",
    .everythingFirst = "Tout télécharger d’abord\n{0} à télécharger maintenant. Il n’y a plus rien à attendre dans le jeu.",
    .option = "Télécharger aussi tout le reste pendant que je joue",
    .plainTwo = "{0}\n\n{1}\n\nOUI : {2}\n\nNON : {3}",
    .plainOne = "{0}\n\n{1}\n\nOK : {2}",

    .noFiles = "Le jeu ne sait pas où prendre ses fichiers.\n\nOuvrez avec le Bloc-notes le fichier realmlist.wtf à côté du programme, ou créez-le, et écrivez ces deux lignes avec les adresses que donne votre serveur :\n\nSET realmList \"adresse du serveur\"\nSET storageAddress \"adresse des fichiers\"\n\nPuis relancez le jeu.\n\nLe dossier du programme : {0}",
    .notOpened = "Impossible d’obtenir les fichiers du jeu depuis {0}.\n\nVérifiez votre connexion à Internet. Si elle fonctionne, vérifiez l’adresse dans le fichier realmlist.wtf à côté du programme, à cette ligne :\n\nSET storageAddress \"{0}\"\n\nCe qui n’a pas marché (en anglais) : {1}",
    .noRoom = "Il n’y a pas assez de place sur le disque. Il faut encore {0} au jeu pour démarrer, et il y a de la place pour {1}.\n\nLibérez de la place, puis relancez le jeu. Ce qui a déjà été téléchargé est gardé.",
    .offline = "Le serveur des fichiers du jeu ne répond pas.\n\nLe jeu démarre avec les fichiers présents. Ce qui n’a jamais été téléchargé manquera tant que le serveur ne répond pas, et ce que le serveur a changé depuis n’est pas là.",
    .missing = "Des fichiers n’ont pas pu être téléchargés : {0}.\n\nLe jeu démarre sans eux et les redemande quand il en a besoin.",

    .silentLoading = "Le serveur des fichiers du jeu ne répond pas. La partie reprendra toute seule quand il répondra. Appuyez sur Échap pour revenir à vos personnages.",
    .silentInPlay = "Le serveur des fichiers du jeu ne répond pas. Des choses peuvent manquer autour de vous jusqu’à ce qu’il réponde ; elles viendront ensuite toutes seules.",
    .fullLoading = "Le disque est plein : le jeu n’a plus de place pour les fichiers de cet endroit. Libérez de la place et la partie reprendra toute seule. Appuyez sur Échap pour revenir à vos personnages.",
    .fullInPlay = "Le disque est plein : le jeu n’a plus de place pour la suite de ses fichiers. Des choses peuvent manquer autour de vous jusqu’à ce que vous libériez de la place ; elles viendront ensuite toutes seules.",
    .leaving = "Retour à vos personnages. Cela peut prendre quelques secondes.",

    .megabytes = "{0} Mo",
    .gigabytes = "{0} Go",
    .point = ',',
    .seconds = "moins d’une minute",
    .minutes = "{0} min environ",
    .hours = "{0} h {1} min environ",
};

const StorageTexts& StorageTexts::Of(std::string_view locale) {
    return locale == "frFR" ? FRENCH : ENGLISH;
}

std::string StorageTexts::Fill(std::string_view text, std::initializer_list<std::string> values) {
    std::string filled;

    for (size_t at = 0; at < text.size(); at++) {
        const size_t number = at + 2 < text.size() && text[at] == '{' && text[at + 2] == '}' ? static_cast<size_t>(text[at + 1] - '0') : values.size();

        if (number < values.size()) {
            filled += values.begin()[number];
            at += 2;
        } else {
            filled += text[at];
        }
    }

    return filled;
}

std::string StorageTexts::Size(uint64_t bytes) const {
    const double megabytes = static_cast<double>(bytes) / 1048576.0;
    const bool isLarge = megabytes >= 1000.0;
    const double value = isLarge ? megabytes / 1024.0 : megabytes;
    char number[32];
    snprintf(number, sizeof(number), "%.*f", value < 100.0 && (isLarge || value < 10.0) ? 1 : 0, value);
    std::string text = number;

    if (const size_t point = text.find('.'); point != std::string::npos) {
        text[point] = this->point;
    }

    return Fill(isLarge ? this->gigabytes : this->megabytes, { text });
}

std::string StorageTexts::Time(uint64_t inSeconds) const {
    const uint64_t minutes = (inSeconds + 59) / 60;

    if (minutes <= 1) {
        return std::string(this->seconds);
    }

    return minutes < 60 ? Fill(this->minutes, { std::to_string(minutes) }) : Fill(this->hours, { std::to_string(minutes / 60), std::to_string(minutes % 60) });
}
