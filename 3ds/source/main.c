#include <3ds.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IR_SHARED_MEMORY_SIZE 0x1000
#define TEXT_MAX_BYTES 112
#define TEXT_MAX_CODE_UNITS 37
#define PACKET_HEADER_SIZE 5

static SwkbdState keyboard;
static char text[TEXT_MAX_BYTES + 1];

static void wait_for_start(void)
{
	printf("Press START to exit.\n");
	while (aptMainLoop())
	{
		hidScanInput();
		if (hidKeysDown() & KEY_START)
			break;
		gspWaitForVBlank();
	}
}

static void print_result(const char* label, Result result)
{
	printf("%s: 0x%08lX\n", label, (unsigned long)result);
	printf("Level %lu, summary %lu, module %lu, description 0x%03lX\n",
		(unsigned long)R_LEVEL(result),
		(unsigned long)R_SUMMARY(result),
		(unsigned long)R_MODULE(result),
		(unsigned long)R_DESCRIPTION(result));
}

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

	void* shared_memory = memalign(0x1000, IR_SHARED_MEMORY_SIZE);
	if (shared_memory == NULL)
	{
		printf("Could not allocate IR memory.\n");
		wait_for_start();
		gfxExit();
		return 1;
	}

	printf("IR shared memory: %p\n", shared_memory);
	printf("Address alignment: 0x%lX\n",
		(unsigned long)((u32)shared_memory & 0xFFF));

	Result result;
	Handle test_memory_block;
	result = svcCreateMemoryBlock(&test_memory_block, (u32)shared_memory,
		IR_SHARED_MEMORY_SIZE, MEMPERM_READ, MEMPERM_READWRITE);
	if (R_FAILED(result))
	{
		printf("Shared-memory block check failed.\n");
		print_result("Memory block", result);
		wait_for_start();
		free(shared_memory);
		gfxExit();
		return 1;
	}
	svcCloseHandle(test_memory_block);

	Handle ir_service;
	result = srvGetServiceHandle(&ir_service, "ir:u");
	if (R_FAILED(result))
	{
		printf("Could not open the 3DS IR service.\n");
		print_result("Service open", result);
		printf("Install the latest TextIR CIA and relaunch it.\n");
		wait_for_start();
		free(shared_memory);
		gfxExit();
		return 1;
	}
	svcCloseHandle(ir_service);

	result = iruInit((u32*)shared_memory, IR_SHARED_MEMORY_SIZE);
	if (R_FAILED(result))
	{
		printf("IRU init failed after service and memory checks.\n");
		print_result("IRU init", result);
		wait_for_start();
		free(shared_memory);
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
			memset(text, 0, sizeof(text));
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
				if (button == SWKBD_BUTTON_NONE)
					printf("\nKeyboard error: %d\n", swkbdGetResult(&keyboard));
				else
					printf("\nSend cancelled.\n");
			}
		}
	}

	iruExit();
	free(shared_memory);
	gfxExit();
	return 0;
}
