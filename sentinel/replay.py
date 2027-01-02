import csv,sys
with open(sys.argv[1], encoding='utf-8-sig', newline='') as source:
    seen=set()
    for row in sorted(csv.DictReader(source),key=lambda r:int(r['timestamp'])):
        if row['packet_hash'] in seen: continue
        seen.add(row['packet_hash'])
        print(row['timestamp'],row['text'].replace('\n',' ').replace('\r',' '),sep='\t')
