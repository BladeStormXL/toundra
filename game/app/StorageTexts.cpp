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

    .programsQuestion = "Install the extensions of {0}?",
    .programsAbout = "This server gives extensions with the game. They are programs: on your computer they can do all that you can do yourself. Go on only if you know this server and trust it.\n\nThe fingerprint of the server’s key:\n{0}\n\nIf the server shows its fingerprint elsewhere, on its website for instance, compare them. From now on only extensions signed with this key are installed.",
    .programsNewKey = "Careful: you trusted another key of this server before, and the line storageKey of realmlist.wtf names a new one. Accept only if the people of the server told you that their key changed.\n\nThe key you trusted:\n{0}\n\n",
    .programsAccept = "Accept\nThe extensions are installed now, and their updates at the next starts.",
    .programs = "Downloading the extensions of the game\n{0}",
    .otherCopy = "Another copy of the game is starting. This one goes on as soon as it is done…",
    .programsRefused = "The extensions of {0} cannot be used, so the game does not start. None of them was installed.\n\nStart the game again a little later. If that does not help, tell the people of the server.\n\nWhat went wrong: {1}",
    .programsOtherKey = "The extensions of {0} are signed with another key than the one you trust. None of them was installed, and the game does not start.\n\nEither the server has a new key, or somebody else has taken its place. Ask the people of the server, and not through this address. If the key is new, they give you a line with storageKey for the file realmlist.wtf beside the program.\n\nThe key you trust:\n{1}\n\nThe key that came:\n{2}",
    .programsOld = "{0} gives older extensions (set {1}) than those it gave before (set {2}). They were not installed, and the game does not start.\n\nStart the game again in a few minutes. If that does not help, tell the people of the server.",
    .programsNeedClient = "This version of the game is too old for the extensions of the server: they need build {0}, and this is build {1}.\n\nGet the new version from the server, then start the game again. Nothing was changed.",
    .programsNotWritten = "The extensions of the game cannot be installed in the folder\n\n{0}\n\nClose the other copies of the game and start it again. If that does not help, check that you may write in this folder, and that no antivirus program removes the files.\n\nWhat went wrong: {1}",

    .programsCut = "The last change of the extensions was cut before its end, in the folder\n\n{0}\n\nand cannot be ended now. So that no mix of old and new extensions runs, the game does not start.\n\nStart it again when the server of the files answers: it puts everything right. If that is not possible, the line SET storageExtensions \"0\" in WTF\\Config.wtf starts the game with the folder Extensions as it is; look into it first, it is then yours to put in order.\n\nWhat went wrong: {1}",
    .programsOffline = "The server {0} does not answer, and its extensions are not all here yet. The game does not start without them.\n\nCheck your Internet connection, then start the game again.",
    .programsNoRecord = "The file that says which key of {0} you trust cannot be read:\n\n{1}\n\nThe extensions were not looked at, and the game does not start. Start it again. If that does not help, delete this file: the game then asks about the key once more. Compare its fingerprint with the one the server shows elsewhere before you accept.",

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

    .programsQuestion = "Installer les extensions de {0} ?",
    .programsAbout = "Ce serveur donne des extensions avec le jeu. Ce sont des programmes : sur votre ordinateur, ils peuvent faire tout ce que vous pouvez faire vous-même. Continuez seulement si vous connaissez ce serveur et lui faites confiance.\n\nL’empreinte de la clé du serveur :\n{0}\n\nSi le serveur montre son empreinte ailleurs, par exemple sur son site, comparez-les. Désormais, seules les extensions signées avec cette clé seront installées.",
    .programsNewKey = "Attention : vous faisiez confiance à une autre clé de ce serveur, et la ligne storageKey de realmlist.wtf en indique une nouvelle. Acceptez seulement si l’équipe du serveur vous a dit que sa clé a changé.\n\nLa clé de confiance jusqu’ici :\n{0}\n\n",
    .programsAccept = "Accepter\nLes extensions sont installées maintenant, et leurs mises à jour aux prochains démarrages.",
    .programs = "Téléchargement des extensions du jeu\n{0}",
    .otherCopy = "Une autre copie du jeu est en train de démarrer. Celle-ci continuera dès qu’elle aura fini…",
    .programsRefused = "Les extensions de {0} ne peuvent pas être utilisées, donc le jeu ne démarre pas. Aucune n’a été installée.\n\nRelancez le jeu un peu plus tard. Si cela ne suffit pas, prévenez l’équipe du serveur.\n\nCe qui n’a pas marché (en anglais) : {1}",
    .programsOtherKey = "Les extensions de {0} sont signées avec une autre clé que celle à laquelle vous faites confiance. Aucune n’a été installée, et le jeu ne démarre pas.\n\nSoit le serveur a une nouvelle clé, soit quelqu’un d’autre a pris sa place. Demandez à l’équipe du serveur, sans passer par cette adresse. Si la clé est nouvelle, elle vous donnera une ligne avec storageKey pour le fichier realmlist.wtf à côté du programme.\n\nLa clé de confiance :\n{1}\n\nLa clé reçue :\n{2}",
    .programsOld = "{0} donne des extensions plus anciennes (lot {1}) que celles données avant (lot {2}). Elles n’ont pas été installées, et le jeu ne démarre pas.\n\nRelancez le jeu dans quelques minutes. Si cela ne suffit pas, prévenez l’équipe du serveur.",
    .programsNeedClient = "Cette version du jeu est trop ancienne pour les extensions du serveur : il leur faut la version {0}, et celle-ci est la {1}.\n\nPrenez la nouvelle version auprès du serveur, puis relancez le jeu. Rien n’a été changé.",
    .programsNotWritten = "Les extensions du jeu ne peuvent pas être installées dans le dossier\n\n{0}\n\nFermez les autres copies du jeu et relancez-le. Si cela ne suffit pas, vérifiez que vous pouvez écrire dans ce dossier et qu’aucun antivirus ne retire les fichiers.\n\nCe qui n’a pas marché (en anglais) : {1}",

    .programsCut = "Le dernier changement des extensions a été coupé avant la fin, dans le dossier\n\n{0}\n\net ne peut pas être terminé maintenant. Pour ne pas mélanger d’anciennes et de nouvelles extensions, le jeu ne démarre pas.\n\nRelancez-le quand le serveur des fichiers répond : il remet tout en ordre. Si ce n’est pas possible, la ligne SET storageExtensions \"0\" dans WTF\\Config.wtf démarre le jeu avec le dossier Extensions tel qu’il est ; regardez-y d’abord, c’est alors à vous de le mettre en ordre.\n\nCe qui n’a pas marché (en anglais) : {1}",
    .programsOffline = "Le serveur {0} ne répond pas, et ses extensions ne sont pas encore toutes là. Le jeu ne démarre pas sans elles.\n\nVérifiez votre connexion à Internet, puis relancez le jeu.",
    .programsNoRecord = "Le fichier qui dit à quelle clé de {0} vous faites confiance ne peut pas être lu :\n\n{1}\n\nLes extensions n’ont pas été examinées, et le jeu ne démarre pas. Relancez-le. Si cela ne suffit pas, supprimez ce fichier : le jeu vous demandera de nouveau votre avis sur la clé. Comparez son empreinte avec celle que le serveur montre ailleurs avant d’accepter.",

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
