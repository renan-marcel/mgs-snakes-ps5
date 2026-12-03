"""PS5 (a console in development mode): the game's RetroAchievements set as a local-mode trophy set.

    python ps5/tools/ra-trophies.py fetch       # the set and its badges from RetroAchievements
    python ps5/tools/ra-trophies.py build       # the trophy set (np-universal-data-system-local-tool)

Everything stays in ps5/trophies/ (git-ignored: RetroAchievements' texts and badges, and what the console SDK makes,
never go in the repository):
    ra_key.txt              your RetroAchievements Web API key (retroachievements.org > Settings > Keys)
    achievements.json       the set as the API returns it (titles, descriptions, points, badges, the triggers)
    badges/<badge>.png      the badges as RetroAchievements has them (64x64): the ones to upscale
    upscaled/[badges/]<badge>.png  your upscaled badges, same names (optional; upscaled/badges/ first; made 512x512)
    icon.png                the trophy set's icon (optional; else ps5/menu/icon0, else the game's RA icon)
    input_files/            the tool's input (trophies_definition.json, events_definition.json, images/)
    sce_sys/                the tool's output (the local-mode .ucp files), for the title's sce_sys
    trophy_map.json         RetroAchievements ID -> trophy ID
    trophies.txt            the title folder's trigger list (link.sh copies it next to eboot.bin)
    title_id.txt            the title ID the console sees (optional): link.sh and the trophy set use it (the data
                            folder stays the repository's, /data/homebrew/PPSA99203)
    ra_login.txt            a RetroAchievements login, "user token" (optional: else the desktop port's settings.ini):
                            the triggers come from rcheevos' patch request, which needs one (the Web API hashes them)

Grades from RetroAchievements points: 50 and up gold, 10 and up silver, else bronze; trophy 0000 is a platinum for
all of them. The SDK tool: PS5_SDK (default C:\\Users\\Renan\\Desktop\\PS5_SDK_11.000)\\host_tools\\bin.
"""
import json
import os
import subprocess
import sys
import urllib.parse
import urllib.request
from pathlib import Path

from PIL import Image

GAME = 3535
root = Path(__file__).resolve().parents[2]
work = root / "ps5" / "trophies"
sdk = Path(os.environ.get("PS5_SDK", r"C:\Users\Renan\Desktop\PS5_SDK_11.000"))
agent = {"User-Agent": "mgs-snakes-tools/1.0"}


def fail(message):
    sys.exit(f"ra-trophies: {message}")


def get(url):
    with urllib.request.urlopen(urllib.request.Request(url, headers=agent), timeout=60) as r:
        return r.read()


def local_title_id():
    """ps5/trophies/title_id.txt: the title ID the console sees (optional; the repository's otherwise). An NP title
    file (nptitle.dat) is only accepted by a title with its own title ID."""
    path = work / "title_id.txt"
    return path.read_text(encoding="utf-8").strip() if path.is_file() else ""


def achievements():
    data = json.loads((work / "achievements.json").read_text(encoding="utf-8"))
    items = sorted(data["Achievements"].values(), key=lambda a: (int(a.get("DisplayOrder") or 0), int(a["ID"])))
    return data, items


def fetch():
    key_file = work / "ra_key.txt"
    key = os.environ.get("RA_API_KEY") or (key_file.read_text().strip() if key_file.is_file() else "")
    if not key:
        fail(f"no Web API key: put it in {key_file} (or RA_API_KEY)")
    raw = get(f"https://retroachievements.org/API/API_GetGameExtended.php?i={GAME}&f=3&y={key}")
    data = json.loads(raw)
    if not data.get("Achievements"):
        fail("the API returned no achievements (key, or the game ID)")
    (work / "achievements.json").write_text(json.dumps(data, indent=1, ensure_ascii=False), encoding="utf-8")
    badges = work / "badges"
    badges.mkdir(exist_ok=True)
    _, items = achievements()
    for a in items:
        out = badges / f"{a['BadgeName']}.png"
        if not out.is_file():
            out.write_bytes(get(f"https://media.retroachievements.org/Badge/{a['BadgeName']}.png"))
    if data.get("ImageIcon"):
        (work / "ra_icon.png").write_bytes(get("https://media.retroachievements.org" + data["ImageIcon"]))
    points = sum(int(a["Points"]) for a in items)
    print(f"{data.get('Title')}: {len(items)} achievements, {points} points; badges in {badges}")
    triggers()


def ra_login():
    """(user, token) of a RetroAchievements login: ps5/trophies/ra_login.txt ("user token"), RA_USER + RA_TOKEN, or
    the desktop port's settings.ini (ra_user / ra_token, saved by its ACHIEVEMENTS page)"""
    login = work / "ra_login.txt"
    if login.is_file():
        parts = login.read_text(encoding="utf-8").split()
        if len(parts) >= 2:
            return parts[0], parts[1]
    if os.environ.get("RA_USER") and os.environ.get("RA_TOKEN"):
        return os.environ["RA_USER"], os.environ["RA_TOKEN"]
    places = [root / "build" / "windows" / "user" / "settings.ini", root / "user" / "settings.ini",
              Path(os.environ.get("APPDATA", "")) / "Twin Snakes Recomp" / "settings.ini"]
    for ini in places:
        if ini.is_file():
            values = dict(line.split("=", 1) for line in ini.read_text(encoding="utf-8", errors="replace").splitlines()
                          if "=" in line and not line.startswith("#"))
            if values.get("ra_user", "-") not in ("", "-") and values.get("ra_token"):
                return values["ra_user"].strip(), values["ra_token"].strip()
    return None


def triggers():
    """The real triggers (the Web API gives only their hashes): rcheevos' own patch request, with a login"""
    login = ra_login()
    if not login:
        print("no RetroAchievements login (ra_login.txt, or log in on the desktop port's ACHIEVEMENTS page): "
              "the triggers are not fetched, and the game unlocks nothing until they are")
        return
    user, token = login
    query = urllib.parse.urlencode({"r": "patch", "u": user, "t": token, "g": GAME})
    patch = json.loads(get(f"https://retroachievements.org/dorequest.php?{query}"))
    if not patch.get("Success", True) or "PatchData" not in patch:
        fail(f"the patch request failed: {patch.get('Error') or patch.get('Code') or 'no PatchData'}")
    memaddr = {int(a["ID"]): a["MemAddr"] for a in patch["PatchData"].get("Achievements", []) if a.get("MemAddr")}
    data, items = achievements()
    found = 0
    for a in data["Achievements"].values():
        if int(a["ID"]) in memaddr:
            a["Trigger"] = memaddr[int(a["ID"])]
            found += 1
    (work / "achievements.json").write_text(json.dumps(data, indent=1, ensure_ascii=False), encoding="utf-8")
    print(f"triggers: {found} of {len(items)}")


def square512(path):
    image = Image.open(path).convert("RGBA")
    side = max(image.size)
    canvas = Image.new("RGBA", (side, side), (0, 0, 0, 255))
    canvas.alpha_composite(image, ((side - image.width) // 2, (side - image.height) // 2))
    return canvas.resize((512, 512), Image.LANCZOS)


def grade(points):
    return "gold" if points >= 50 else "silver" if points >= 10 else "bronze"


def build():
    data, items = achievements()
    if len(items) > 9998:
        fail("too many achievements for trophy IDs")
    inputs = work / "input_files"
    images = inputs / "images"
    images.mkdir(parents=True, exist_ok=True)
    upscaled = 0
    for i, a in enumerate(items, start=1):
        name = f"{a['BadgeName']}.png"
        mine = next((p for p in (work / "upscaled" / "badges" / name, work / "upscaled" / name) if p.is_file()),
                    work / "upscaled" / name)
        upscaled += mine.is_file()
        square512(mine if mine.is_file() else work / "badges" / f"{a['BadgeName']}.png").save(images / f"trop{i:04d}.png")
    icon = next(p for p in (work / "icon.png", root / "ps5" / "menu" / "icon0.png", work / "ra_icon.png") if p.is_file())
    square512(icon).save(images / "icon0.png")
    square512(icon).save(images / "trop0000.png")
    title = data.get("Title") or "Metal Gear Solid: The Twin Snakes"

    objects = [{
        "objectId": "_trophySet", "objectType": "trophySet",
        "metadata": {"trophySetVersion": "1.0", "trophySchemaVersion": "0.90", "defaultLanguage": "en-US",
                     "name": {"en-US": title},
                     "images": [{"en-US": {"type": "512x512", "url": "images\\icon0.png"}}], "platform": ["PS5"]},
        "links": {"trophyGroups": [{"position": 1, "objectId": "_baseGameGroup"}]},
    }, {
        "objectId": "_baseGameGroup", "objectType": "trophyGroup",
        "metadata": {"trophyGroupId": "0000", "sortKey": "0001", "name": {}, "isBaseGameGroup": True},
        "links": {"trophySet": {"objectId": "_trophySet"},
                  "trophies": [{"position": 1, "objectId": "platinum"}] +
                              [{"position": i + 1, "objectId": f"ra{a['ID']}"} for i, a in enumerate(items, start=1)]},
    }]

    def trophy(object_id, number, grade_name, name, description, extra=None):
        metadata = {"trophyId": f"{number:04d}", "sortKey": f"{number + 1:04d}", "hidden": False, "grade": grade_name,
                    "images": [{"type": "512x512", "url": f"images\\trop{number:04d}.png"}], "hasReward": False,
                    "name": {"en-US": name}, "description": {"en-US": description}, "reward": {"name": {}}}
        metadata.update(extra or {})
        return {"objectId": object_id, "objectType": "trophy", "metadata": metadata,
                "links": {"parentTrophyGroup": {"objectId": "_baseGameGroup"}}}

    objects.append(trophy("platinum", 0, "platinum", title, "Every other trophy unlocked."))
    mapping = {}
    for i, a in enumerate(items, start=1):
        objects.append(trophy(f"ra{a['ID']}", i, grade(int(a["Points"])), a["Title"].strip()[:64],
                              (a["Description"] or "").strip()[:256], {"platinumTrophyObjectId": "platinum"}))
        mapping[str(a["ID"])] = i
    (inputs / "trophies_definition.json").write_text(json.dumps({"objects": objects}, indent=1, ensure_ascii=False),
                                                     encoding="utf-8")
    (inputs / "events_definition.json").write_text(json.dumps({"events": []}, indent=4), encoding="utf-8")
    (work / "trophy_map.json").write_text(json.dumps(mapping, indent=1), encoding="utf-8")
    # the title folder's trigger list (ps5/game/ps5_trophy_list.h): RA ID, trophy ID, MemAddr, tab-separated
    with open(work / "trophies.txt", "w", encoding="utf-8", newline="\n") as f:
        f.write("# ra_id\ttrophy_id\tmemaddr (ps5/tools/ra-trophies.py)\n")
        for a in items:
            f.write(f"{a['ID']}\t{mapping[str(a['ID'])]}\t{a.get('Trigger') or ''}\n")
    with_trigger = sum(1 for a in items if a.get("Trigger"))
    if with_trigger < len(items):
        print(f"warning: {len(items) - with_trigger} achievements have no trigger (fetch with a login): they never unlock")

    tool = sdk / "host_tools" / "bin" / "np-universal-data-system-local-tool.exe"
    if not tool.is_file():
        fail(f"no {tool} (PS5_SDK)")
    out = work / "sce_sys"
    out.mkdir(exist_ok=True)
    # the tool reads the title's param.json in its output folder: the game's
    param = json.loads((root / "ps5" / "game" / "sce_sys" / "param.json").read_text(encoding="utf-8"))
    title_id = local_title_id()
    if title_id:  # (the same title ID link.sh gives the title: the trophy set's IDs follow it)
        param["contentId"] = param["contentId"].replace(param["titleId"], title_id)
        param["titleId"] = title_id
    (out / "param.json").write_text(json.dumps(param, indent=2), encoding="utf-8")
    subprocess.run([str(tool), "generate", str(inputs), "-o", str(out)], check=True)
    made = sorted(str(p.relative_to(out)) for p in out.rglob("*") if p.is_file())
    print(f"{len(items)} trophies + platinum ({upscaled} upscaled badges, {len(items) - upscaled} from the 64x64 ones)")
    print(f"{out}: {', '.join(made)}")


if __name__ == "__main__":
    if len(sys.argv) != 2 or sys.argv[1] not in ("fetch", "build"):
        fail("usage: ra-trophies.py fetch | build")
    work.mkdir(parents=True, exist_ok=True)
    fetch() if sys.argv[1] == "fetch" else build()
