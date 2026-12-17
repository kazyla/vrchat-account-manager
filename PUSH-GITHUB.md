# Push this project to GitHub / Pousser ce projet sur GitHub

1. Create an empty repository on GitHub (no README, no license). / Crée un dépôt vide sur GitHub (sans README ni licence).
2. In this folder, open a terminal and run (replace the URL) / Dans ce dossier, ouvre un terminal et tape (remplace l'adresse) :

```
git init
git add .
git commit -m "VRC Account Manager 3.1.0 (moteur natif C++)"
git branch -M main
git remote add origin https://github.com/YOUR-NAME/vrchat-account-manager.git
git push -u origin main
```

Password prompt = a Personal Access Token (GitHub > Settings > Developer settings > Tokens, scope `repo`). / Le « mot de passe » demandé est un jeton d'accès personnel (droit `repo`).

`.gitignore` keeps binaries, `dist/`, `build/` and personal settings out of the repository. / `.gitignore` exclut les binaires, `dist/`, `build/` et les réglages personnels.
