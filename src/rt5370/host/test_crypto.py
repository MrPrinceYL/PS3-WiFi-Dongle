import ctypes, hashlib, hmac, os, sys
lib = ctypes.CDLL(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'librt5370host.so'))
print('selftest', lib.wc_selftest())
# cross-check PRF/PTK against Python's hmac
pmk, aa, spa, an, sn = os.urandom(32), os.urandom(6), os.urandom(6), os.urandom(32), os.urandom(32)
out = ctypes.create_string_buffer(48)
lib.wc_ptk(pmk, aa, spa, an, sn, out)
d = min(aa, spa) + max(aa, spa) + min(an, sn) + max(an, sn)
ref = b''.join(hmac.new(pmk, b'Pairwise key expansion\0' + d + bytes([i]), hashlib.sha1).digest() for i in range(3))[:48]
print('ptk', out.raw == ref)
