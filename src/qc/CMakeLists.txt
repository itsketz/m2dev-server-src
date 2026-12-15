file(GLOB_RECURSE QC_SOURCES "*.h" "*.cpp")

add_executable(qc ${QC_SOURCES})

target_link_libraries(qc 
	liblua 
)

# Schritt 3d: qc braucht weder Sockets (ws2_32) noch Threads noch libmd -
# frueher pauschal mitgelinkt, jetzt nur noch liblua (bringt libm selbst mit).
