# the library page's test script (M2): no built-in tapes; the stick's rack empty; WAVs chosen onto it, put on decks,
# played; taken off (refused while playing); the rack filled to 64 and the 65th refused; the stick pulled out.
#   python3 tests/host/rack_full.py OUT.txt     (tests/run_host_tests.sh; STICKIMG is stick_img's many stick)
# Test stick (many): the top: LOOPS/ alone; /LOOPS: A/ Alpha/ Breaks/ Zeta/ (.hidden left out), Root 01..12;
# Breaks: Funk/, Break 01..30; Funk: Funk 01..10; Alpha: Alpha 01..08; Zeta: Zeta 01..10.
import sys
L = []
cur = [0]
def w(*a): L.append(" ".join(str(x) for x in a))
def go(row):
    d = row - cur[0]
    if d:
        w("turn SELECT", d)
        w("wait 60")
    cur[0] = row
def sel(wait=120):
    w("tap SEL"); w("wait", wait)
def listed(rows):                    # a folder listed: the cursor at its top
    w("wait 400"); w("expect lib_state 2"); w("expect lib_rows", rows); cur[0] = 0

w("wait 2700")
w("expect rack 0")
w("expect deck1_loaded 0")
w("expect deck4_loaded 0")
w("tap SAVE"); w("wait 200"); w("expect lib_on 1"); w("shot l0-nostick.png")
w("tap GLO"); w("wait 200"); w("expect lib_on 0")
w("turn SELECT 9"); w("wait 100"); w("turn K1 1"); w("wait 100")
w("usbh stick STICKIMG"); w("wait 2500")
w("expect drive 1"); w("expect rack_stick 1"); w("expect rack 0"); w("expect lib_state 2"); w("expect lib_rows 1")
w("tap SAVE"); w("wait 300"); w("expect lib_on 1"); w("expect lib_cur 0")
sel(); listed(17); w("shot l1-root.png")             # the stick's top: LOOPS/ alone; into it
go(5); sel(); go(6); sel()                         # Root 01, Root 02 (".." first)
w("expect rack 2"); w("expect rack_ok 1")
go(3); sel(); listed(32)                           # Breaks
go(2); sel(); go(3); sel(); go(23); sel()          # Break 01, 02, 22
w("expect rack 5"); w("expect rack_ok 1"); w("shot l2-breaks.png")
w("tap OCT-"); w("wait 400"); w("expect lib_rows 17"); w("expect lib_cur 3"); cur[0] = 3
w("shot l3-back.png")
w("tap SAVE"); w("wait 200"); w("expect lib_on 0")
# the four decks filled as the first four went on the rack (Root 01, Root 02, Break 01, Break 02); deck 2 onto tape
# 5 (Break 22), so Root 02 is on none
w("expect deck1_tape 1"); w("expect deck2_tape 2"); w("expect deck3_tape 3"); w("expect deck4_tape 4")
w("turn SELECT 1"); w("wait 100")
w("turn K1 3"); w("wait 600"); w("wait 300")
w("expect deck2_tape 5")
w("tap PLAY"); w("wait 100"); w("turn SELECT -1"); w("wait 100"); w("tap PLAY"); w("wait 1500")
w("expect deck1_under 0"); w("expect deck2_under 0"); w("expect sk_ramp_bad 0"); w("expect sk_ramp_ok >10")
w("shot l4-decks.png")
# off the rack: refused while deck 1 plays Root 01; Root 02 (on no deck) taken off, deck 2's tape one down
w("tap SAVE"); w("wait 300")
go(5); sel(200); w("expect rack 5")
go(6); sel(200); w("expect rack 4"); w("expect rack_ok 1"); w("expect deck2_tape 4"); w("expect deck1_tape 1")
w("tap SAVE"); w("wait 200"); w("tap PLAY"); w("wait 800")   # deck 1 paused (it is selected; on the library
w("tap SAVE"); w("wait 300")                                  # page PLAY is its preview's), the page again
go(5); sel(200); w("expect rack 3"); w("expect deck1_loaded 0"); w("expect deck2_tape 3"); w("expect rack_ok 1")
w("wait 500"); w("expect deck2_under 0"); w("expect sk_ramp_bad 0")
w("shot l5-removed.png")
sel(200); w("expect rack 4"); w("expect rack_ok 1"); w("expect deck1_tape 4")   # Root 01 again (onto deck 1, empty)
# fill it: the rest of Root (3 .. 12), Breaks (27 more), Funk (10), Alpha (8), then Zeta till full
for row in range(7, 17):
    go(row); sel(80)
w("expect rack 14")
go(3); sel(); listed(32)
for row in range(2, 32):
    if row in (2, 3, 23):
        continue
    go(row); sel(80)
w("expect rack 41")
go(1); sel(); listed(11)                           # Funk
for row in range(1, 11):
    go(row); sel(80)
w("expect rack 51")
w("tap OCT-"); w("wait 400"); w("expect lib_cur 1"); cur[0] = 1   # back in Breaks, on Funk/
w("tap OCT-"); w("wait 400"); w("expect lib_cur 3"); cur[0] = 3   # LOOPS, on Breaks/
go(2); sel(); listed(9)                            # Alpha
for row in range(1, 9):
    go(row); sel(80)
w("expect rack 59")
w("tap OCT-"); w("wait 400"); cur[0] = 2
go(4); sel(); listed(11)                           # Zeta
for row in range(1, 7):
    go(row); sel(80)
w("expect rack 64"); w("expect rack_ok 1")
go(7); sel(200); w("expect rack 64")               # the 65th: the rack full
w("shot l6-full.png")
w("expect sk_errors 0"); w("expect io_errors 0"); w("expect deck2_under 0")
# the decks: deck 2 still plays; turn deck 1 to the last
w("tap SAVE"); w("wait 200")
w("turn K1 70"); w("wait 600"); w("wait 400")
w("expect deck1_tape 64")
w("tap PLAY"); w("wait 1200"); w("expect deck1_under 0"); w("expect sk_ramp_bad 0")
w("shot l7-last.png")
# the stick pulled out: the rack empty, the decks emptied (faded)
w("usbh unplug"); w("wait 400")
w("expect rack_stick 0"); w("expect rack 0"); w("expect deck1_loaded 0"); w("expect deck2_loaded 0")
w("tap SAVE"); w("wait 300"); w("shot l8-gone.png")
open(sys.argv[1], "w").write("\n".join(L) + "\n")
print(len(L), "lines")
