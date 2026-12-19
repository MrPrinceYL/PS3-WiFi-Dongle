# Builds librt5370host.so (WSL/Linux) for tools/rthost.py
librt5370host.so: harness.c ../core/*.c ../core/*.h
	gcc -shared -fPIC -O2 -Wall -Wno-unused-function -Wno-unused-value -fno-strict-aliasing -fno-stack-protector \
	    -o $@ harness.c ../core/rt5370_core.c ../core/wpa_crypto.c
