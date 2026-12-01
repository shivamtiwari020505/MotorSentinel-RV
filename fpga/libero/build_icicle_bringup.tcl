# Run only through tools/fpga_build.py, which creates a disposable, pinned
# reference checkout and snapshots our sources into the run directory.
set msrv_source [file dirname [file dirname [file dirname [file normalize [info script]]]]]
if {![info exists ::env(MSRV_REFERENCE_DIR)]} {
    error "use tools/fpga_build.py --target icicle-bringup"
}
set msrv_reference [file normalize $::env(MSRV_REFERENCE_DIR)]
set msrv_expected {fd0aebb95776a726d3dc6d42c0dd7d0bec89d798}
if {[string trim [exec git -C $msrv_reference rev-parse HEAD]] ne $msrv_expected} {
    error "Icicle reference revision mismatch"
}
set msrv_version [get_libero_version]
if {![regexp {^2025\.2([. ]|$)} $msrv_version]} {
    error "Libero SoC 2025.2 is required"
}
puts "MSRV: Libero $msrv_version"
set msrv_rtl [file join $msrv_source rtl motorsentinel_bringup_apb.sv]
if {![file isfile $msrv_rtl]} { error "missing bring-up RTL: $msrv_rtl" }
cd $msrv_reference
# Upstream names the project from the reference Git commit. Never reopen a
# prior generated project: that would skip the base creation path.
if {[file exists BASE_DESIGN_FD0AEBB9]} { error "reference build directory already exists" }
set ::argv {MPFS250T MSS_LINUX}
set ::argc [llength $::argv]
source MPFS_ICICLE_KIT_REFERENCE_DESIGN.tcl
project_settings -verilog_mode {SYSTEM_VERILOG}

# Enable slot 6 without changing the existing peripheral slots.
configure_core -component_name {FIC_3_0x4000_0xxx} -params {APBSLOT6ENABLE:true}
generate_component -component_name {FIC_3_0x4000_0xxx}
sd_update_instance -sd_name {FIC_3_ADDRESS_GENERATION} -instance_name {FIC_3_0x4000_0xxx_0}
sd_connect_pin_to_port -sd_name {FIC_3_ADDRESS_GENERATION} \
    -pin_name {FIC_3_0x4000_0xxx_0:APBmslave6} -port_name {MSRV_APB}
save_smartdesign -sd_name {FIC_3_ADDRESS_GENERATION}
generate_component -component_name {FIC_3_ADDRESS_GENERATION}

create_links -library {work} -hdl_source $msrv_rtl
build_design_hierarchy
create_hdl_core -file $msrv_rtl -module {motorsentinel_bringup_apb} -library {work} -package {}
hdl_core_add_bif -hdl_core_name {motorsentinel_bringup_apb} \
    -bif_definition {APB:AMBA:AMBA2:slave} -bif_name {APBslave} \
    -signal_map {PADDR:PADDR PENABLE:PENABLE PWRITE:PWRITE PRDATA:PRDATA
                 PWDATA:PWDATA PREADY:PREADY PSLVERR:PSLVERR PSELx:PSEL}
sd_update_instance -sd_name {FIC_3_PERIPHERALS} -instance_name {FIC_3_ADDRESS_GENERATION_1}
sd_instantiate_hdl_core -sd_name {FIC_3_PERIPHERALS} \
    -hdl_core_name {motorsentinel_bringup_apb} -instance_name {MSRV_BRINGUP}
sd_connect_pins -sd_name {FIC_3_PERIPHERALS} \
    -pin_names {FIC_3_ADDRESS_GENERATION_1:MSRV_APB MSRV_BRINGUP:APBslave}
sd_connect_pins -sd_name {FIC_3_PERIPHERALS} -pin_names {PCLK MSRV_BRINGUP:PCLK}
sd_connect_pins -sd_name {FIC_3_PERIPHERALS} -pin_names {PRESETN MSRV_BRINGUP:PRESETn}
save_smartdesign -sd_name {FIC_3_PERIPHERALS}
generate_component -component_name {FIC_3_PERIPHERALS}
sd_update_instance -sd_name $top_level_name -instance_name {FIC_3_PERIPHERALS_1}

# The upstream script downgrades these DRC errors. Require a clean integration.
smartdesign -memory_map_drc_change_error_to_warning 0 \
    -bus_interface_data_width_drc_change_error_to_warning 0 \
    -bus_interface_id_width_drc_change_error_to_warning 0
save_smartdesign -sd_name $top_level_name
generate_component -component_name $top_level_name -recursive 1
build_design_hierarchy
derive_constraints_sdc
save_project
run_tool -name {SYNTHESIZE}
run_tool -name {PLACEROUTE}
run_tool -name {VERIFYTIMING}
save_project
puts "MSRV: build complete; review timing and DRC reports before board use"
