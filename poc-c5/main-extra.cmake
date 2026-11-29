
# Kod border routera w OpenThread używa mDNS, ale linker ustawia bibliotekę mDNS przed OpenThread: dołączamy ją w całości.
idf_component_get_property(m2s_mdns espressif__mdns COMPONENT_LIB)
target_link_libraries(${COMPONENT_LIB} PUBLIC -Wl,--whole-archive $<TARGET_FILE:${m2s_mdns}> -Wl,--no-whole-archive)
