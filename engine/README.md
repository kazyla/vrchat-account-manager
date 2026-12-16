# Gestionnaire de comptes VRChat (usage personnel, Windows)

Application Node.js **locale** avec une petite interface web pour :

1. gérer plusieurs comptes VRChat (identifiant, mot de passe, clé OTP, surnom local) dans un coffre chiffré ;
2. vous connecter automatiquement **dans le client VRChat** (mode bureau) : l'application pilote la souris et le clavier, puis saisit identifiant, mot de passe et code 2FA ;
3. changer le pseudo (`displayName`) d'un compte via l'API VRChat.

Le serveur n'écoute que sur `127.0.0.1`. Rien ne quitte votre machine, hormis les appels à `api.vrchat.cloud`.

---

## 0. Version légère (sans Electron) : `Gestionnaire VRChat.exe`

Un seul petit processus Node (≈ 20 Mo de mémoire privée au repos) au lieu d'Electron (plusieurs processus Chromium).

- **Lancement :** double-clic sur `Gestionnaire VRChat.exe` (dans le dossier `Gestionnaire-VRChat`, à garder complet : `public\`, `defaults\`, `build\` et `native\` sont à côté de l'exe). Aucune installation.
- **Arrière-plan :** une icône apparaît près de l'horloge (parfois sous la flèche ^). Menu (clic droit ou clic) : *Ouvrir le gestionnaire*, *Arrêter la séquence en cours (F9)*, *Lancer avec Windows*, *Quitter*. L'infobulle de l'icône indique « connexion en cours » pendant une séquence.
- **Interface :** elle s'ouvre dans une fenêtre « application » d'Edge (ou Chrome si Edge est absent), avec un profil dédié. **Fermer la fenêtre libère toute sa mémoire** : il ne reste que le petit processus du gestionnaire. Si le coffre est déjà ouvert, la fenêtre se rouvre sans redemander le mot de passe maître (code de lancement à usage unique, 30 s).
- **`--background`** démarre sans ouvrir de fenêtre (utilisé par « Lancer avec Windows »). **`--diagnostic`** vérifie les fichiers nécessaires et écrit `diagnostic.txt`.
- **Données :** `%APPDATA%\gestionnaire-comptes-vrchat\` (identique à la version Electron : le coffre existant est repris tel quel). Erreurs fatales : `erreur.log` au même endroit.
- **Arrêts d'urgence :** F9, Échap maintenue 1 s, mouvement continu de la souris, ou le menu de l'icône. La mini-barre « Arrêter » flottante de la version Electron n'existe plus dans cette version.
- **Windows SmartScreen** peut avertir (exe non signé) : « Informations complémentaires » → « Exécuter quand même ».
- **Reconstruire :** `npm install`, puis `node tools/build.js win` (voir `MODIFICATIONS.md`). `npm start` lance la version développement (icône incluse si le dossier `native` existe).

---

## Statut de connexion réel (confirmé par l'API VRChat)

Le statut d'un compte ne vient plus seulement de ce que le script voit à l'écran :
- **Pas encore connecté** : rien n'a été fait avec ce compte depuis le lancement.
- **Connexion en cours…** : la séquence tourne.
- **Connecté à l'écran, API non confirmée** : le jeu affiche la connexion, mais l'API ne dit pas encore « en ligne » (3 contrôles à 3, 9 et 19 s).
- **Connecté dans le jeu (confirmé par l'API)** : l'API VRChat (`GET /auth/user`, champ `state` = `online`) confirme que le compte est dans le jeu.
- **Déconnecté** : un autre compte s'est connecté (l'ancien passe à « Déconnecté » dès le début du changement), la séquence a échoué, ou le jeu n'est plus connecté à ce compte (surveillance toutes les 90 s, 2 contrôles de suite).

Boutons de la fiche : **Actualiser** (relit l'état avec la session enregistrée, sans nouvelle connexion) et **Connexion API** (connexion complète si besoin ; pour un compte à code par e-mail, une fenêtre demande le code). Si une séquence échoue ou est arrêtée, l'ancien compte est revérifié par l'API et rétabli s'il est toujours en ligne. Au déverrouillage, les comptes déjà en ligne sont repérés. Le code TOTP utilisé par le jeu n'est jamais rejoué vers l'API (attente du code suivant). Limite : je n'ai pas pu tester contre le vrai serveur VRChat ; si l'API ne renvoie pas `state`, le statut reste « Connecté à l'écran, API non confirmée ».

---

## 1. Installation

Prérequis : **Windows 10/11**, **Node.js 20 LTS ou plus récent** ([nodejs.org](https://nodejs.org)).

```powershell
cd vrchat-account-manager
npm install
npm start
```

Le navigateur s'ouvre sur `http://127.0.0.1:3210/`.

- Au **premier lancement**, choisissez un **mot de passe maître** (8 caractères minimum). Il chiffre tout le coffre et **ne peut pas être récupéré** : si vous l'oubliez, supprimez `data/vault.enc` et recommencez.
- Ouvrez **Réglages** et remplacez l'e-mail du **User-Agent** par le vôtre (VRChat exige un User-Agent identifiable pour l'API).

Si `npm install` échoue sur `@nut-tree-fork/nut-js` ou `uiohook-napi`, voir la section Dépannage.

## 2. Utilisation rapide

1. **Ajouter un compte** : identifiant/e-mail, mot de passe, clé OTP facultative (base32 comme `JBSWY3DPEHPK3PXP`, ou l'URL `otpauth://…` du QR code), surnom.
2. Sélectionnez le compte dans la liste de gauche.
3. **Se connecter dans le jeu** : lancez VRChat en mode bureau, connecté à *n'importe quel* compte, puis cliquez sur le bouton. Ne touchez plus à la souris pendant la séquence.
4. **Changer le pseudo** : passe par l'API (voir section 5).
5. **Double authentification** : la fiche du compte indique la méthode exigée par VRChat (TOTP, code par e-mail, aucune) et si la clé OTP est enregistrée. Le bouton **Vérifier** l'interroge via l'API VRChat (une requête ; pour un compte à code par e-mail, VRChat envoie alors un e-mail). La méthode est aussi mémorisée à chaque connexion API. Si VRChat exige un TOTP mais qu'aucune clé n'est enregistrée, la connexion dans le jeu est **refusée tout de suite**, avant de toucher au jeu, plutôt que de se bloquer au milieu.
6. Mots de passe et clés OTP sont masqués ; « Afficher » les révèle 20 secondes. Le code TOTP courant s'affiche avec un compte à rebours.

## 3. Calibration (recommandée)

**La calibration n'est plus obligatoire.** Le dossier `defaults/` contient des **modèles intégrés**, découpés dans vos captures d'écran (VRChat en français, 1920×1080). Ils sont automatiquement redimensionnés à la taille de la fenêtre (testés de 1280×720 à 2560×1440, en 16:9) : l'application reconnaît donc l'écran affiché dès le premier lancement. Si vous calibrez un élément, votre modèle (`templates/`) remplace le modèle intégré. À défaut de reconnaissance, les **coordonnées de secours** (en % de la fenêtre) prennent le relais.

Calibrez uniquement si la reconnaissance échoue : jeu dans une autre langue, interface ou thème différents, fenêtre qui n'est pas en 16:9, échelle d'affichage Windows différente de 100 % avec capture faite à une autre échelle. L'écran de calibration indique pour chaque élément « Modèle intégré » ou « Calibré le … » ; « Tester » donne le score obtenu.

**Éléments à fond transparent.** Sous l'engrenage du menu rapide, l'icône « agrandir » et les libellés posés sur le tourbillon de connexion, le fond est translucide : il change selon le monde ou la scène derrière. Pour ces éléments (modèles intégrés *et* calibrés), seule la **silhouette** (le masque de l'icône ou du texte, plus un liseré d'1 px) est comparée, pas le fond. Mesuré sur l'engrenage posé sur des fonds très différents (monde sombre ou clair, tourbillon, bruit, damier, rayures, dégradé), le score reste entre 0,91 et 0,99, contre 0,83 à 0,85 en comparant aussi le fond. Seuls les fonds où l'icône est pratiquement invisible (gris uni de la même teinte, damier très contrasté) mettent la reconnaissance en échec ; l'application suit alors les coordonnées de secours.

Bouton **Calibration** → une **pop-up flottante en bas à droite** s'ouvre (le reste de l'interface reste utilisable). Pendant une calibration ou un test, elle se réduit à la consigne en cours et à un bouton **Arrêter**. Pour chaque élément :

1. amenez VRChat dans l'état indiqué (le texte d'aide est affiché) ;
2. cliquez sur **Calibrer** : VRChat passe au premier plan ;
3. placez la souris **au centre de l'élément** et appuyez sur **F8** ;
4. l'application déplace le curseur hors de l'élément (VRChat dessine son propre curseur), capture l'image dans `templates/` et enregistre la position ;
5. **Tester** vérifie que l'élément est bien repéré à l'écran.

Points importants, d'après vos captures :

| Élément | À capturer dans l'état suivant |
|---|---|
| Engrenage | Menu rapide ouvert (Échap), engrenage non sélectionné (gris) |
| Agrandir | Panneau « Paramètres » du menu rapide |
| Changer de compte | Grand menu, colonne PARAMÈTRES |
| **OUI** (confirmation) | Fenêtre « Êtes-vous sûr de vouloir vous déconnecter ? » affichée après le clic sur « Changer de compte ». Visez le centre du texte **OUI** |
| E-mail et mot de passe | Écran « Bienvenue sur VRChat » |
| Champs nom d'utilisateur / mot de passe | **Champs vides** (texte grisé visible). Pour le mot de passe, visez la partie gauche du champ, pas l'icône œil |
| Se connecter / Vérifier | Bouton **grisé** (formulaire vide). L'application le repère *avant* de remplir les champs, puis clique à cet emplacement |
| Champ du code 2FA | Champ vide (« 123456 » grisé) |
| *Libellé « Nom d'utilisateur »* (optionnel) | Écran de connexion : texte au-dessus du champ. Permet de reconnaître le formulaire **même s'il est déjà rempli** |
| *Champ du code ACTIF et vide* (optionnel) | Écran du code TOTP : le champ est déjà actif (bordure verte, curseur clignotant, compteur « 0 / 6 »). Le modèle intégré vient de votre capture |
| *Lien « Utiliser une autre méthode »* (optionnel) | Écran du code TOTP : lien gris en bas à gauche. N'existe pas sur l'écran du code par e-mail ; sert à reconnaître l'écran TOTP même quand le champ est actif, vide ou rempli |
| *Lien « Renvoyer l'e-mail »* (optionnel) | Écran du code par e-mail : lien vert en bas du panneau. N'existe que sur cet écran, ce qui permet de le distinguer de l'écran du code TOTP |
| *Repère en jeu* (optionnel) | Un élément fixe du HUD une fois connecté (ex. icône micro) : confirme la réussite de façon fiable |

> Vos captures montrent l'écran de code **par e-mail**. L'écran du code **TOTP** n'y figure pas : calibrez « Champ du code » et « Bouton de validation » sur l'écran réellement affiché pour un compte avec TOTP (les coordonnées de secours viennent de l'écran e-mail et seront proches).

## 4. Déroulement de la connexion dans le jeu

### Reprise intelligente

Avant de cliquer, l'application **regarde où en est le jeu** (une seule capture, comparée aux modèles intégrés ou calibrés ; environ 0,1 à 0,5 s) et reprend **immédiatement** à la bonne étape, sans rejouer le début ni attendre :

| Écran reconnu au départ | Reprise à… |
|---|---|
| En jeu, aucun menu | `Échap`, puis engrenage |
| Menu rapide ouvert | engrenage |
| Panneau « Paramètres » du menu rapide déjà ouvert (même engrenage vert) | « agrandir » |
| Grand menu « Paramètres » déjà ouvert | « Changer de compte » |
| Fenêtre « Êtes-vous sûr de vouloir vous déconnecter ? » déjà affichée | clic sur « OUI » |
| Écran « Bienvenue sur VRChat » | « E-mail et mot de passe » |
| Formulaire de connexion | saisie de l'identifiant |
| Écran du code 2FA déjà affiché | saisie du code (voir note) |

Autres automatismes :
- **Échap prudent** : si aucun menu n'est reconnu, un premier `Échap` est envoyé ; si rien n'apparaît (le menu était peut-être déjà ouvert, donc fermé par l'`Échap`), un second est envoyé. Le second n'est tenté que si l'engrenage est calibré, pour ne pas refermer un menu correctement ouvert.
- **Vérification après chaque clic** : l'application attend l'écran suivant. S'il n'apparaît pas et que l'élément cliqué est toujours là (clic manqué, jeu qui rame), elle reclique (3 essais maximum) ; elle ne reclique jamais si l'écran a déjà changé.
- **Champs déjà remplis** : le texte existant est sélectionné (Ctrl+A) puis remplacé par le collage.
- **Formulaire déjà rempli ou prérempli** : il est reconnu grâce au libellé « Nom d'utilisateur » ; les champs et le bouton sont alors cliqués sans attente, à leur position connue.
- **Si un écran n'est pas reconnu** (autre langue, autre mise en page…), l'application suit les coordonnées de secours ; calibrez alors les éléments concernés.

Limites : l'application ne sait pas quel compte est actuellement connecté (elle ne lit pas le texte à l'écran), donc elle relance toujours la connexion du compte choisi. Si l'écran du code 2FA est déjà affiché, elle suppose qu'il correspond à ce compte : en cas d'erreur, revenez en arrière avec la flèche du panneau et relancez.

### Étapes

1. Fenêtre « VRChat » mise au premier plan (titre exact, réglable).
2. `Échap` → clic sur l'engrenage → « agrandir » → « Changer de compte ».
3. Fenêtre de confirmation « Êtes-vous sûr de vouloir vous déconnecter ? » → clic sur **OUI** (jamais sur NON : la position repérée est contrôlée par rapport à la position attendue).
4. Attente de l'écran « Bienvenue sur VRChat » → « E-mail et mot de passe ».
5. Clic dans « Nom d'utilisateur », saisie ; clic dans « Mot de passe », saisie ; clic sur « Se connecter ».
6. Écran 2FA : l'écran du code TOTP est reconnu par son lien « Utiliser une autre méthode » ou par son champ **actif** (bordure verte, « 0 / 6 »), l'écran du code par e-mail par le lien « Renvoyer l'e-mail ». Le type de code attendu est lu **sur l'écran** (présence du lien « Renvoyer l'e-mail », propre à l'écran du code par e-mail ; le libellé « Code de vérification » est commun aux deux écrans et n'est donc pas utilisé) :
   - **écran du code TOTP + clé OTP enregistrée** : le code est généré automatiquement au dernier moment (s'il reste moins de *N* secondes de validité, 3 par défaut, l'application attend le code suivant). **Aucune fenêtre, aucune saisie.**
   - **écran du code par e-mail** : une fenêtre vous demande le code reçu. Si le compte a une clé OTP, un bouton **« Utiliser ma clé TOTP »** permet de tenter le code TOTP à la place.
   - **écran du code TOTP mais aucune clé OTP enregistrée** : une fenêtre vous demande le code de votre application d'authentification.
7. Vérification : retour en jeu (repère calibré) ou disparition des écrans de connexion. Sinon l'erreur s'affiche dans le journal et en notification.

**Mode turbo (activé par défaut)** : la séquence s'enchaîne sans aucune pause. Dès qu'un élément est détecté (recherches locales en boucle, quelques millisecondes d'écart), le clic part : déplacement → **5 ms** → appui → **5 ms** → relâchement (réglage « Délai souris → clic »). Les champs sont remplis par collage, sans attente : un PowerShell préchauffé reste ouvert pendant la séquence, et le presse-papiers est vidé peu après la confirmation de chaque collage (sans bloquer ; annulé si la valeur suivante arrive avant, et vidé de toute façon à la fin). Les positions du formulaire (mot de passe, bouton) et du bouton de validation du code sont **déduites** d'un seul élément repéré, sans recherche d'image supplémentaire. Mesuré sur un jeu simulé : depuis le formulaire de connexion, tout est fini en ~0,4 s (2,9 s sans turbo).

Si des clics sont manqués à cause de la vitesse, le script reclique de lui-même (vérification après chaque clic), mais vous pouvez aussi augmenter le « Délai souris → clic » (10 à 16 ms ≈ une image du jeu) ou décocher le mode turbo.

**Curseur rangé après chaque clic** : le jeu dessine son propre curseur, qui masquait le bouton suivant (par ex. « E-mail et mot de passe » juste après le clic sur « OUI »). Le curseur est donc déplacé dans une zone neutre (haut gauche de la fenêtre) après chaque clic. **Pas immédiatement** : le jeu lit la position de la souris à l'image suivante (≈ 12 à 50 ms), pas à l'instant du relâchement ; ranger le curseur trop vite faisait tomber le clic dans le vide. Le curseur reste donc en place le « Délai avant de ranger la souris » (100 ms par défaut, réglable), le rangement se fait sans bloquer la séquence, et il est annulé si une autre action de souris commence avant. Si vos clics sont encore manqués, augmentez ce délai (par ex. 200 ms) ; si le curseur masque l'écran suivant, diminuez-le.

**Vérification de la saisie** : l'aspect du champ est mémorisé juste avant le collage (après avoir attendu que le clic ait rendu le champ actif, sinon ce changement serait pris pour le texte), puis comparé après le collage (Ctrl+A, Ctrl+V). Cela marche quel que soit l'état du champ (actif, inactif, prérempli). Si rien ne change (champ inactif, ou texte identique déjà présent), le script clique, **vide le champ**, attend quelques images et recommence, puis passe à la frappe en dernier recours. Le presse-papiers est vidé dès que le collage est constaté.

**Écran non reconnu après la connexion** : si le formulaire a disparu mais qu'aucun modèle ne reconnaît l'écran suivant, le script poursuit avec les positions de secours au lieu d'attendre 35 s (selon la 2FA connue du compte).

**Écran du code** : en passant de l'e-mail/mot de passe au code, le champ est déjà actif : le code est collé **sans clic** sur le champ (si rien n'apparaît, le script clique puis recommence). Après une saisie manuelle dans l'interface (code par e-mail), le champ est cliqué par sécurité.

**Saisie du texte** : par défaut, la valeur est placée dans le presse-papiers, collée avec Ctrl+A puis Ctrl+V, puis le presse-papiers est vidé dans les ~100 ms qui suivent. La valeur est marquée « à exclure de l'historique Windows (Win+V) et du presse-papiers cloud ». Si le presse-papiers échoue, ou si le champ reste vide après le collage (détecté par image si le champ est calibré), l'application passe à la frappe caractère par caractère.

**Arrêt d'urgence** : gros bouton **Arrêter maintenant** affiché au milieu de l'écran de l'interface pendant la séquence (ainsi que le bouton du journal), touche **F9** (dans le jeu, à tout moment), **Échap maintenue 1 s**, ou **mouvement continu de la souris** (seuil réglable, désactivable). F9 et Échap maintenue nécessitent le hook clavier. Les attentes de transition (chargement après « Changer de compte », attente du code e-mail) suspendent la surveillance de la souris, car le jeu peut repositionner le curseur.

## 5. Changement de pseudo (API)

Flux : `GET /auth/user` (Basic) → si 2FA : `POST /auth/twofactorauth/totp/verify` (code généré), ou saisie du code reçu par e-mail dans l'interface → `PUT /users/{userId}` avec `{ displayName }`. Si VRChat réclame le mot de passe actuel, **une seule** relance est faite avec `currentPassword`.

- La session (cookies `auth` et `twoFactorAuth`) est **chiffrée** dans le coffre et réutilisée ; une connexion complète n'a lieu que si elle a expiré.
- Les erreurs VRChat sont affichées en clair (pseudo déjà pris, délai minimal entre deux changements, limite de débit 429…).
- Respect des limites : au moins 1,5 s entre deux requêtes (réglable), **aucune boucle** de nouvelle tentative, et 30 s minimum entre deux connexions complètes d'un même compte.

## 6. Sécurité

- `data/vault.enc` : AES-256-GCM, clé dérivée du mot de passe maître avec scrypt (N = 2¹⁷). Chaque secret est en plus chiffré individuellement ; en mémoire il reste chiffré et n'est ouvert qu'au moment de l'utilisation.
- Aucun mot de passe, clé OTP ou cookie en clair sur le disque. Le journal masque tout secret utilisé pendant une séquence.
- `data/config.json` (réglages) contient uniquement des données non secrètes : délais, calibration, User-Agent.
- Serveur lié à `127.0.0.1`, contrôle des en-têtes `Host`/`Origin`, en-tête `X-Requested-With` obligatoire, jeton de session aléatoire par déverrouillage, politique CSP stricte.
- **Durée de la session** : le coffre reste ouvert tant que vous agissez, et se verrouille tout seul après **2 h sans action** (réglable, 0 = jamais). Un compte à rebours est affiché en haut de la page. Un rechargement de la page (F5) **ne redemande pas** le mot de passe (le jeton est gardé pour l'onglet) ; plusieurs onglets peuvent être ouverts en même temps ; un mauvais mot de passe saisi dans un autre onglet ne ferme pas la session en cours. Une séquence en cours n'est jamais interrompue par le verrouillage. Fermer l'onglet ou arrêter le serveur verrouille le coffre.
- **Session VRChat (API)** : les cookies sont enregistrés (chiffrés) avec leur date, réutilisés tant que VRChat les accepte, et la fiche du compte indique leur ancienneté. Quand VRChat les refuse, une seule reconnexion est faite (avec TOTP automatique si la clé est enregistrée).
- Le hook clavier global (uiohook) n'est actif que pendant une calibration ou une séquence ; il ne journalise aucune frappe.
- Sauvegardez `data/vault.enc` (il est inutilisable sans votre mot de passe maître).

## 7. Réglages

| Réglage | Rôle |
|---|---|
| **Mode turbo** | Enchaîne les actions sans pause, clic dès la détection (activé par défaut). Impose une vitesse d'au moins ×6 aux petites attentes restantes |
| **Délai souris → clic** (turbo) | Délai entre déplacement, appui et relâchement du clic (5 ms par défaut) |
| **Verrouillage automatique** | Minutes d'inactivité avant verrouillage du coffre (120 par défaut ; 0 = jamais) |
| **Délai avant de ranger la souris** | Temps pendant lequel le curseur reste sur le bouton après un clic (100 ms par défaut), le temps que le jeu traite le clic ; puis il est rangé hors de l'interface |
| **Stabilité des menus animés** | Attente (40 ms par défaut) que la position d'un menu qui glisse ou d'une fenêtre qui zoome soit stable avant de cliquer ; 0 = désactivé |
| **Vitesse** (hors turbo) | Multiplicateur appliqué à tous les délais de la séquence (1,5 par défaut ; 1 = normale, 2 = deux fois plus rapide). Les attentes liées au jeu (chargements sans modèle calibré) et au code TOTP ne sont jamais accélérées. Si des clics sont « ratés » ou si le jeu n'a pas le temps de réagir, baissez la vitesse |
| Délai entre actions | Pause après chaque clic/saisie (300 ms, divisée par la vitesse) |
| Timeout par étape | Attente maximale d'un élément avant les coordonnées de secours (15 s) |
| Seuil de reconnaissance | Score minimal de correspondance d'image (0,85) |
| Saisie du texte | Presse-papiers + Ctrl+V, ou frappe |
| Écran | Automatique (fenêtre VRChat) ou un écran précis |
| Titre de fenêtre | Titre **exact** de la fenêtre du jeu (`VRChat`) |
| Marge TOTP | Secondes minimales de validité avant de saisir un code (3) |
| Arrêt d'urgence | Souris (seuil en pixels, 150 par défaut), Échap maintenue |

Le port se change dans `data/config.json` (`"port"`), puis redémarrer.

## 8. Dépannage

**« Fenêtre VRChat introuvable »** : VRChat doit tourner en mode bureau (pas VR). Le titre doit être exactement `VRChat` ; sinon corrigez-le dans les réglages.

**Élément non trouvé / coordonnées de secours utilisées** : l'élément n'était pas visible, ou le modèle ne correspond plus.
- Utilisez **Tester** : le journal indique le meilleur score obtenu. Si le score est proche du seuil, baissez légèrement « Seuil de reconnaissance » (0,80).
- Refaites la calibration dans l'état exact indiqué (champs vides, boutons grisés, menu non survolé).
- Évitez une souris ou une fenêtre masquant l'élément ; gardez VRChat au premier plan.

**Échelle d'affichage Windows différente de 100 %** : les captures sont faites en pixels physiques ; si vous changez l'échelle (125 %, 150 %) *après* la calibration, les modèles ne correspondent plus. Recalibrez après tout changement d'échelle. Si les clics tombent à côté, passez l'échelle à 100 % (Paramètres → Affichage) : Node n'est pas toujours conscient du DPI, ce qui décale les coordonnées.

**Résolution ou format différents** : les modèles sont à la taille réelle ; recalibrez si la résolution du jeu change. Les coordonnées de secours sont en pourcentages, donc plutôt tolérantes, mais seulement en 16:9. Préférez le **plein écran fenêtré** (borderless).

**Plusieurs écrans** : la capture d'écran de nut-js est fiable sur l'**écran principal**. Placez VRChat sur l'écran principal ; sinon testez le réglage « Écran ».

**La fenêtre VRChat ne passe pas au premier plan** : Windows limite le vol de focus. L'application tente `focus()` puis `AppActivate` ; cliquez une fois dans VRChat avant de lancer, ou lancez la séquence depuis la même session de bureau.

**Le collage ne marche pas** : passez « Saisie du texte » sur *Frappe*. La frappe utilise l'injection Unicode (indépendante de l'AZERTY) mais est plus lente. Si le presse-papiers échoue, vérifiez que PowerShell n'est pas bloqué par une stratégie d'entreprise.

**Le code 2FA est refusé** : vérifiez l'heure de Windows (synchronisation automatique, sinon les codes TOTP sont décalés). Si la saisie prend du temps, augmentez la « marge TOTP ».

**Le clic tombe à côté de « Agrandir » ou de « OUI »** : ces éléments apparaissent dans un menu qui glisse ou une fenêtre qui zoome. Le script relit leur position et ne clique que lorsqu'elle est stable (réglage « Stabilité des menus animés » ; augmentez-le, par ex. 80, si le menu de votre jeu s'anime lentement). Il apprend aussi le décalage de la zone de jeu (fenêtre avec barre de titre, bordures invisibles…) grâce aux éléments qu'il reconnaît, et le répercute sur les positions de secours des autres. Si le décalage persiste, calibrez l'élément concerné (la position de la souris au moment du F8 sert alors de référence).

**La séquence s'arrête toute seule (« souris déplacée »)** : l'arrêt ne se déclenche que sur un mouvement *continu* (au moins trois déplacements en ~1 s dont le total dépasse le seuil, 150 px par défaut). Un saut isolé du curseur provoqué par le jeu est ignoré. Si cela arrive quand même, augmentez le seuil ou désactivez cette protection (l'arrêt par Échap maintenue et le bouton restent actifs).

**Échap maintenue ne fait rien / hook clavier indisponible** : `uiohook-napi` n'a pas pu se charger ; le journal l'indique. Réinstallez (`npm install`) ; la calibration passe alors par un compte à rebours de 8 s au lieu de F8.

**Erreurs d'installation de `npm install`** : utilisez Node 20 LTS, supprimez `node_modules`, relancez. Les modules natifs fournissent des binaires précompilés pour Windows x64 ; pas besoin d'outils de compilation en principe.

**Erreur 429 / limite de débit VRChat** : attendez quelques minutes. L'application ne réessaie jamais automatiquement.

**Pseudo refusé** : VRChat impose un délai minimal entre deux changements et refuse les pseudos déjà pris ; le message exact de VRChat est repris dans l'interface.

## 9. Structure du projet

```
package.json
README.md
src/
  server.js       serveur Express (127.0.0.1), routes API, flux d'événements
  storage.js      coffre chiffré AES-256-GCM (scrypt + HKDF)
  accounts.js     gestion des comptes (ajout, modification, suppression, secrets)
  totp.js         clés OTP (base32 / otpauth://) et codes TOTP
  vrchatApi.js    client API VRChat (cookies, 2FA, changement de pseudo)
  automation.js   séquence de connexion dans le client, calibration, arrêt d'urgence
  vision.js       reconnaissance d'image (corrélation normalisée, JavaScript pur)
  winutil.js      presse-papiers discret, écrans, focus (PowerShell)
  hotkeys.js      touche F8 et arrêt par Échap maintenue (uiohook-napi)
  config.js       réglages non secrets (data/config.json)
  logger.js       journal en direct, masquage des secrets
public/           interface (index.html, style.css, app.js)
defaults/         modèles d'images intégrés (découpés dans vos captures, 1920×1080, français)
templates/        modèles d'images créés par votre calibration (prioritaires sur defaults/)
data/             coffre chiffré et réglages (créés au premier lancement)
```

## 10. À savoir

- Ce projet est destiné à un **usage personnel** sur vos propres comptes. L'API VRChat n'est pas officiellement supportée : elle peut changer, et VRChat peut limiter ou refuser des requêtes. Utilisez-la avec modération.
- Le fork gratuit `@nut-tree-fork/nut-js` n'embarque plus de module de reconnaissance d'image : celui-ci est donc fourni par `src/vision.js` (JavaScript pur, basé sur `jimp`).
- Les mises à jour de l'interface de VRChat peuvent déplacer ou renommer des éléments : recalibrez alors les étapes concernées.
