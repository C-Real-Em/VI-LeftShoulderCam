"""Validate the native pivot's addresses and instruction anchors against the user's
original game image. Usage: python check_image.py game_scarlett_master.exe"""
import sys,struct,hashlib
image=open(sys.argv[1],'rb').read()
pe=struct.unpack_from('<I',image,60)[0]
assert image[pe:pe+4]==b'PE\x00\x00'
n=struct.unpack_from('<H',image,pe+6)[0]
opt=struct.unpack_from('<H',image,pe+20)[0]
assert struct.unpack_from('<I',image,pe+8)[0]==1794606036
assert struct.unpack_from('<I',image,pe+80)[0]==0xb06d000
base=struct.unpack_from('<Q',image,pe+48)[0]
sections=[struct.unpack_from('<8sIIII',image,pe+24+opt+40*i) for i in range(n)]
def rd(a,n):
    for name,vsize,va,rs,ro in sections:
        if va<=a<a+n<=va+rs:return image[ro+a-va:ro+a-va+n]
    raise ValueError(hex(a))
for a,b in [(0x65b8cb8,0xd9e750),(0x65b8c78,0x4a8b90),(0x65b60b8,0x42121e0),(0x63d96d8,0x3222ce0),(0x65b8e08,0x975e60),(0x65b8808,0xed4c80)]:
    assert struct.unpack('<Q',rd(a,8))[0]==base+b
anchors={
 0x5720b00:'56 48 83 ec 20 48 8d 51 10 48 89 ce',
 0x975fef:'48 8b 4e 38 e8 08 ab da 04',
 0x976004:'48 8b 4e 40',
 0xed4da9:'48 8b 4e 40',
 0xed4de8:'48 8b 4e 48',
 0x975ff3:'e8 08 ab da 04',
 0x97600f:'e9 9c b1 da 04',
 0xed4de3:'e8 18 bd 84 04',
 0xed4dec:'e8 bf c3 84 04',
 0x5720b0c:'e8 ff 80 d8 fa',
 0x5720b20:'e9 6b 81 d8 fa',
 0x572124e:'48 8b 89 10 02 00 00 c4 e2 79 18 21',
 0x57213b6:'48 8b 86 10 02 00 00',
 0x5073c10:'48 8b 05 d1 b0 98 04 c3',
 0x585a55e:'4c 89 a6 10 02 00 00 4c 89 be 18 02 00 00',
 0xd9e7eb:'48 8b 86 10 02 00 00',
 0xd9e9b6:'48 8b 86 18 02 00 00',
 0x51245d1:'48 8b 0c 1f 48 8b 01 ff 50 18',
 0x5858736:'48 8d 05 73 d9 d5 00',
 0x3222bcc:'e8 3f 5b 63 02 48 8d 05 f8 6a 1b 03 48 89 07',
 0x585898c:'4c 8d a6 a0 35 00 00 4c 8d 8e 80 35 00 00 4c 8d 86 10 30 00 00',
 0x420e013:'48 8b 81 10 09 00 00',
 0x420e029:'48 8b 81 18 09 00 00',
 0x5073b33:'48 8b 88 10 09 00 00',
 0xd9e830:'c4 e2 79 18 00 c4 e2 79 18 68 04 c4 e2 79 18 70 08',
 0xd9e9c4:'c4 e2 79 18 08 c4 e2 79 18 50 04 c4 e2 79 18 58 08'
}
for a,s in anchors.items():assert rd(a,len(bytes.fromhex(s)))==bytes.fromhex(s),hex(a)
print(f'PASS: 6 vtable slots + {len(anchors)} instruction anchors, including both direct rebuild callers and offset reads; game SHA256 '+hashlib.sha256(image).hexdigest())
