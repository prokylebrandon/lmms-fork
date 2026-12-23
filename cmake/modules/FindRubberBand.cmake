# Redistribution and use is allowed according to the terms of the New BSD license.
# For details see the accompanying COPYING-CMAKE-SCRIPTS file.

include(ImportedTargetHelpers)

find_package_config_mode_with_fallback(RubberBand RubberBand::rubberband
	LIBRARY_NAMES "rubberband" "librubberband"
	INCLUDE_NAMES "rubberband/RubberBandStretcher.h"
	PKG_CONFIG rubberband
	PREFIX RubberBand
)

include(FindPackageHandleStandardArgs)

find_package_handle_standard_args(RubberBand
	REQUIRED_VARS RubberBand_LIBRARY RubberBand_INCLUDE_DIRS
	VERSION_VAR RubberBand_VERSION
)
