import json
from decimal import Decimal as D
T0 = 1796083200  # 2026-12-01T00:00:00Z
US = 1_000_000
def us(x): return int(D(x) * US)           # offsets given as decimal strings, in seconds
def iso(u):
    s, f = divmod(u, US)
    h, m, sec = s//3600, (s%3600)//60, s%60
    return f"2026-12-01T{h:02d}:{m:02d}:{sec:02d}" + (f".{f:06d}" if f else "") + "Z"
def rn(u): return (T0 * US + u) * 1000
trades = [  # id, trade time offset (s), price, size
 (100, "10", "92999.5", "0.05"),           # before the capture started
 (101, "40.5", "93000.00", "0.1"), (102, "50", "93001", "0.2"),
 (103, "65.1", "93005.5", "0.5"), (104, "80", "93010.25", "0.25"),
 (105, "90", "93002", "1"), (106, "119.9", "93004.75", "0.12345678"),
 (107, "120", "93004.75", "0.3"), (108, "150", "93020", "0.4"),
 (109, "179.999999", "93015", "0.15"),
 (110, "240.000001", "93015", "2.5"), (111, "250", "93030.5", "0.75"),
 (112, "285", "93001.25", "1.125"),
 (113, "301", "93002", "0.5"), (114, "315", "93003", "0.25"),
 (115, "350", "93004", "0.5"),             # after the capture stopped
]
def match(tid, t, p, s, kind="match", product="BTC-USD"):
    return {"type": kind, "trade_id": tid, "maker_order_id": "0a1b2c3d-0000-4000-8000-%012d" % (tid*2),
            "taker_order_id": "0a1b2c3d-0000-4000-8000-%012d" % (tid*2+1), "side": "buy" if tid % 2 else "sell",
            "size": s, "price": p, "product_id": product, "sequence": 5000000 + tid, "time": iso(us(t))}
# arrival delays in seconds; 104 and 106 arrive late, 105 first
delay = {104: "10.1", 106: "0.3"}
frames = [(us("30.5"), {"type": "subscriptions", "channels": [{"name": "matches", "product_ids": ["BTC-USD", "ETH-USD"], "account_ids": None}]}),
          (us("30.6"), match(100, "10", "92999.5", "0.05", kind="last_match")),
          (us("30.6"), match(900, "12", "1700.5", "1", kind="last_match", product="ETH-USD"))]
for tid, t, p, s in trades:
    if tid in (100, 115):
        continue
    frames.append((us(t) + us(delay.get(tid, "0.05")), match(tid, t, p, s)))
frames.append((us("45"), {"type": "heartbeat", "sequence": 1, "last_trade_id": 101, "product_id": "BTC-USD", "time": iso(us("45"))}))
frames.append((us("100"), match(901, "99", "1701", "2", product="ETH-USD")))
frames.append((us("180.5"), match(109, "179.999999", "93015", "0.15")))   # replayed after a reconnect
frames.append((us("320"), {"type": "heartbeat", "sequence": 2, "last_trade_id": 114, "product_id": "BTC-USD", "time": iso(us("320"))}))
frames.sort(key=lambda x: x[0])
with open("tests/data/bars/2026-12-01.jsonl", "w") as f:
    for r, fr in frames:
        f.write(json.dumps({"recv_ns": rn(r), "msg": json.dumps(fr, separators=(",", ":"))}) + "\n")
buckets = {}
for tid, t, p, s in trades:
    buckets.setdefault(int(D(t) // 60), []).append((tid, D(p), D(s)))
rows = []
for m in sorted(buckets):
    b = sorted(buckets[m]); pr = [x[1] for x in b]
    rows.append((T0 + 60*m, min(pr), max(pr), b[0][1], b[-1][1], sum(x[2] for x in b)))
rows.sort(reverse=True)
num = lambda d: format(d.normalize(), 'f')
with open("tests/data/bars/rest_candles.json", "w") as f:
    f.write("[" + ",".join("[%d,%s,%s,%s,%s,%s]" % (r[0], *map(num, r[1:])) for r in rows) + "]\n")
