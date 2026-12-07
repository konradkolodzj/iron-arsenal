// Polish texts for squads.cpp: {English, Polish}. Check with: python tools/lang_check.py
// ---- the default squads (their names become the player's own; battle.cpp uses them for the enemy's squads too)
{"Grenadier squad", "Drużyna grenadierów"},
{"Rifle squad", "Drużyna strzelców"},
{"MG 34 team", "Sekcja MG 34"},
{"DP-27 MG team", "Sekcja rkm DP-27"},
{"PzB 39 AT team", "Sekcja rusznic PzB 39"},
{"PTRD AT team", "Sekcja rusznic PTRD"},
{"No men in it yet", "Nie ma jeszcze żołnierzy"},
{"At most 10 men in a squad", "Najwyżej 10 żołnierzy w drużynie"},
{"Two men stand on the same spot", "Dwóch żołnierzy stoi w tym samym miejscu"},

// ---- the squad designer: tags drawn inside the men's circles, roles
{"MG", "km"}, // also the "MG" of gunShort() (pl_defs.inc)
{"AT", "PP"},
{"R", "S"},
{"Machine gunner", "Celowniczy km"},
{"Anti-tank rifleman", "Strzelec rusznicy ppanc."},
{"Rifleman", "Strzelec"},
{"%s added (%s)", "Dodano: %s (%s)"},

// ---- left: squads and the palette
{"Squads", "Drużyny"},
{"+ New squad", "+ Nowa drużyna"},
{"New squad %d", "Nowa drużyna %d"},
{"An empty squad: drag soldiers into the formation, then weapons onto them.",
 "Pusta drużyna: przeciągnij żołnierzy do szyku, a potem broń na nich."},
{"Duplicate", "Duplikuj"},
{"Delete squad", "Usuń drużynę"},
{"Palette: drag into the formation", "Paleta: przeciągnij do szyku"},
{"Soldiers", "Żołnierze"},
{"Soldier with a rifle", "Żołnierz z karabinem"},
{"A soldier with a rifle. Drop him where he should stand.", "Żołnierz z karabinem. Upuść go tam, gdzie ma stać."},
{"A soldier carrying a machine gun.", "Żołnierz z karabinem maszynowym."},
{"A soldier carrying an anti-tank rifle.", "Żołnierz z rusznicą przeciwpancerną."},
{"Weapons", "Broń"},
{"Drop on a man to hand it to him", "Upuść na żołnierza, aby mu ją dać"},
{"%s: every man with one adds a fifth of a full squad's rifle fire. Cheap.",
 "%s: każdy żołnierz z tą bronią dodaje jedną piątą ognia karabinowego pełnej drużyny. Tania."},
{"%s: a stream of fire that pins and cuts down infantry. +40 to recruit, and an MG from the armory.\n"
 "If its gunner falls, a rifleman of the squad picks it up.",
 "%s: strumień ognia, który przygważdża i kosi piechotę. +40 do kosztu rekrutacji i km ze zbrojowni.\n"
 "Gdy celowniczy padnie, km przejmuje strzelec z drużyny."},
{"%s: punches through the thin armour of cars and light tanks. +30 to recruit.\nSeveral in one squad fire together.",
 "%s: przebija cienki pancerz samochodów pancernych i lekkich czołgów. +30 do kosztu rekrutacji.\n"
 "Kilka rusznic w jednej drużynie strzela razem."},

// ---- middle: the formation
{"%d men", "%d żołnierz|%d żołnierzy|%d żołnierzy"},
{"^ the enemy ^", "^ wróg ^"},
{"1 square = a quarter of a map tile (about 1 m)", "1 kratka = ćwierć pola mapy (ok. 1 m)"},
{"%s taken out of the squad", "%s: usunięty z drużyny"},
{"He carries the %s now", "Teraz ma: %s"},
{"Someone stands there already", "Ktoś już tam stoi"},
{"%s placed", "Ustawiono: %s"},
{"leader", "dowódca"},
{"%s (%s)\nDrag to move him, right-click to take him out.\nDrop a weapon on him to swap his.",
 "%s (%s)\nPrzeciągnij, aby go przesunąć; kliknij prawym, aby go usunąć.\nUpuść na niego broń, aby ją wymienić."},
{"Drag soldiers here from the palette", "Przeciągnij tu żołnierzy z palety"},
{"Ready: recruit it in the Armory.", "Gotowa: zrekrutuj ją w Zbrojowni."},

// ---- right: cost and what it can do
{"Recruiting one", "Koszt rekrutacji"},
{"%d x %s  (armory: %d)", "%d x %s  (zbrojownia: %d)"},
{"In battle", "W walce"},
{"Men %d, hit points %d", "Żołnierze: %d, punkty życia: %d"},
{"Rifle fire: %d%% of a full squad", "Ogień karabinowy: %d%% pełnej drużyny"},
{"Machine guns: %d (each a full stream of fire)", "Karabiny maszynowe: %d (każdy to pełny strumień ognia)"},
{"Anti-tank rifles: %d (pen %d mm)", "Rusznice ppanc.: %d (przebicie %d mm)"},
{"Target size %.2f", "Wielkość celu %.2f"},
{"The men keep the places you give them when the squad moves; the leader (the first man) is where you send it. "
 "If a man with a machine gun or an anti-tank rifle falls, a rifleman picks it up.",
 "Żołnierze trzymają wyznaczone miejsca, gdy drużyna się przemieszcza; dowódca (pierwszy żołnierz) idzie tam, dokąd ją wyślesz. "
 "Gdy padnie żołnierz z karabinem maszynowym lub rusznicą ppanc., jego broń przejmuje strzelec."},
{"Up to 10 men. Drag to move, right-click to take one out.", "Do 10 żołnierzy. Przeciągnij, aby przesunąć; kliknij prawym, aby usunąć."},
