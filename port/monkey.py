import random, sys
r = random.Random(int(sys.argv[1])); t = 2.5; out = []; log = []
def ev(s, d=0.08):
    global t; out.append(f"{t:.2f} {s}"); t += d
def pt(): return (r.choice([44,45,200,300,420,616,617, r.randrange(44,618)]), r.choice([22,23,200,439,440, r.randrange(22,441)]))
def click(x,y): ev(f"down {x} {y}"); ev("up", 0.15)
def drag():
    x,y = pt(); ev(f"move {x} {y}"); ev(f"down {x} {y}")
    for _ in range(r.randrange(0,4)):
        a,b = pt() if r.random()<0.8 else (r.randrange(0,640), r.randrange(0,480)); ev(f"move {a} {b}")
    ev("up", 0.2)
# Goodies/Toolbox dialogs: keys and the places their buttons are
tools = [40,60,80,100,120,140,160,180,200,220,240,260,260,260,260,280,300]
while t < 26:
    c = r.random()
    if c < 0.18: click(20, r.choice(tools))
    elif c < 0.34: click(59 + 32*r.randrange(0,14), 461)
    elif c < 0.38: click(515, r.choice([452,469]))
    elif c < 0.41: click(r.choice([15,25]), r.randrange(345,405))
    elif c < 0.45: ev(f"cmd {r.choice('zcvxazzdefghprtuyo')}", 0.4)
    elif c < 0.49:
        mx = r.choice([20,52,92,145,210]); ev(f"down {mx} 8"); ev(f"move {mx+30} {r.randrange(22,300)}"); ev("up", 0.4)
        if r.random() < 0.7: click(r.choice([140,220,260,357,420,422,468,483,514,264,200,300]), r.choice([105,137,139,152,175,208,214,236,276,294,312,327,362,424,r.randrange(60,420)]))
    elif c < 0.52: x,y = pt(); ev(f"move {x} {y}")
    else: drag()
ev("quit")
print("; ".join(out))
