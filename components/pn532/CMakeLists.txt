idf_component_register(
	SRCS
		pn532.c
		pn532_driver.c
		pn532_driver_i2c.c
		pn532_driver_hsu.c
		pn532_driver_spi.c
		nfc_driver.c
		nfc_service.c

	INCLUDE_DIRS
		include
	REQUIRES
		driver
)
