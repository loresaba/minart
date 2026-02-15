all: minart.c
	$(CC) -Wall -W -Wno-unused-but-set-variable -O2 -o minart minart.c -lm

clean:
	rm -rf minart 
