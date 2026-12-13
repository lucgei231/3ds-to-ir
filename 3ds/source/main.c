#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IR_SHARED_MEMORY_SIZE 0x1000
#define TEXT_MAX_BYTES 112
#define TEXT_MAX_CODE_UNITS 37
#define PACKET_HEADER_SIZE 5

static bool send_text(const char* text)
{
	u8 packet[PACKET_HEADER_SIZE + TEXT_MAX_BYTES];
	size_t text_size = strlen(text);

	if (text_size == 0 || text_size > TEXT_MAX_BYTES)
		return false;

	memcpy(packet, "CYD1", 4);
	packet[4] = (u8)text_size;
	memcpy(packet + PACKET_HEADER_SIZE, text, text_size);

	Result result = iruSendData(packet, (u32)(PACKET_HEADER_SIZE + text_size), true);
	if (R_FAILED(result))
	{
		printf("IR send failed: 0x%08lX\n", (unsigned long)result);
		return false;
	}

	return true;
}

int main(void)
{
	gfxInitDefault();
	consoleInit(GFX_TOP, NULL);

	void* shared_memory = linearMemAlign(IR_SHARED_MEMORY_SIZE, 0x1000);
	if (shared_memory == NULL)
	{
		printf("Could not allocate IR memory.\n");
		printf("Press START to exit.\n");
		while (aptMainLoop())
		{
			hidScanInput();
			if (hidKeysDown() & KEY_START)
				break;
			gspWaitForVBlank();
		}
		gfxExit();
		return 1;
	}

	Result result = iruInit((u32*)shared_memory, IR_SHARED_MEMORY_SIZE);
	if (R_FAILED(result))
	{
		printf("Could not initialize 3DS IR: 0x%08lX\n", (unsigned long)result);
		printf("Press START to exit.\n");
		while (aptMainLoop())
		{
			hidScanInput();
			if (hidKeysDown() & KEY_START)
				break;
			gspWaitForVBlank();
		}
		linearFree(shared_memory);
		gfxExit();
		return 1;
	}

	consoleClear();
	printf("TextIR - experimental sender\n\n");
	printf("A: type and send text\n");
	printf("START: exit\n\n");
	printf("IR uses the 3DS IrDA-SIR hardware.\n");
	printf("A VS1838B 38 kHz receiver may not\n");
	printf("be able to decode this signal.\n");

	while (aptMainLoop())
	{
		gspWaitForVBlank();
		gfxSwapBuffers();
		hidScanInput();

		if (hidKeysDown() & KEY_START)
			break;

		if (hidKeysDown() & KEY_A)
		{
			char text[TEXT_MAX_BYTES + 1] = {0};
			SwkbdState keyboard;
			swkbdInit(&keyboard, SWKBD_TYPE_NORMAL, 2, TEXT_MAX_CODE_UNITS);
			swkbdSetHintText(&keyboard, "Text to send to the CYD");

			SwkbdButton button = swkbdInputText(&keyboard, text, sizeof(text));
			if (button == SWKBD_BUTTON_RIGHT && text[0] != '\0')
			{
				printf("\nSending: %s\n", text);
				if (send_text(text))
					printf("IR transfer completed.\n");
			}
			else
			{
				printf("\nSend cancelled.\n");
			}
		}
	}

	iruExit();
	linearFree(shared_memory);
	gfxExit();
	return 0;
}
