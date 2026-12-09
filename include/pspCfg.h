#ifndef PSPCFG_H_
#define PSPCFG_H_

/* Convert a macro's expanded value to a string literal. */
#define STRINGIFY_IMPL(x) #x
#define STRINGIFY(x)      STRINGIFY_IMPL(x)

/**
 * @file pspCfg.h
 * @brief Build-time configuration for the selected Payment Service Provider
 * (PSP).
 *
 * PURPOSE
 *   Centralize PSP identity, connection defaults and PSP-specific integration
 *   switches. Application modules should use PSP_CFG_* instead of checking
 *   PSP_SELECTED or hard-coding provider IP addresses and ports.
 *
 * SCOPE
 *   - These are firmware defaults, NOT per-terminal configuration values.
 *   - Host/TMS-provisioned settings should override these defaults at runtime.
 *   - ISO 8583 fields, TPDU/framing, MAC rules, terminal/merchant identifiers,
 *     key indexes, and transaction capabilities must come from the PSP's
 *     approved integration specification, not guessed here.
 *   - Do not store PINs, cryptographic keys, credentials, PANs or track data
 *     in this header or expose them in diagnostic logs.
 *
 * HOW TO SELECT
 *   The default provider is PNA. A build can also set PSP_SELECTED using
 *   a compiler definition (for example: -DPSP_SELECTED=PSP_PNA).
 *
 * IMPORTANT
 *   The PNA endpoint below was carried over from the existing project.
 *   Confirm its environment (test/production), transport security, and
 *   current validity against official PSP provisioning before deployment.
 */

/*==========================================================================
 * 1. PSP IDENTIFIERS AND BUILD SELECTION
 *==========================================================================*/

#define PSP_PNA   0
#define PSP_OTHER 1

#ifndef PSP_SELECTED
#define PSP_SELECTED PSP_PNA /* Default build profile. */
#endif

#if (PSP_SELECTED != PSP_PNA) && (PSP_SELECTED != PSP_OTHER)
#error "pspCfg.h: Unsupported PSP_SELECTED value."
#endif

/*==========================================================================
 * 2. GENERIC TRANSPORT TYPES
 *
 * These constants describe the socket transport, not the application-level
 * financial message format (for example, ISO 8583).
 *==========================================================================*/

#define PSP_TRANSPORT_TCP 1 /* Plain TCP: use only when PSP policy permits. */
#define PSP_TRANSPORT_TLS 2 /* TCP with authenticated TLS. */

/*==========================================================================
 * 3. PSP-SPECIFIC PROFILE
 *
 * Every PSP profile must define all PSP_CFG_* fields in this section.
 * Configure OTHER only when verified provider settings are available.
 *==========================================================================*/

#if PSP_SELECTED == PSP_PNA

#define PSP_CFG_NAME "PNA"

/* Default host and port. Host may be an IPv4/IPv6 literal or DNS name. */
#define PSP_CFG_PRIMARY_HOST "087107134151"
#define PSP_CFG_PRIMARY_PORT 4080

/* Disable failover until the PSP provides a valid secondary endpoint. */
#define PSP_CFG_FAILOVER_ENABLED 0
#define PSP_CFG_BACKUP_HOST      ""
#define PSP_CFG_BACKUP_PORT      0U

/* Existing-project TCP example; VERIFY with PNA before production use. */
#define PSP_CFG_TRANSPORT PSP_TRANSPORT_TCP

#elif PSP_SELECTED == PSP_OTHER

/* Replace this branch with the new PSP's VERIFIED configuration.
 * Do not silently fall back to an empty host or port 0.
 *
 * Required definitions:
 *   PSP_CFG_NAME
 *   PSP_CFG_PRIMARY_HOST
 *   PSP_CFG_PRIMARY_PORT
 *   PSP_CFG_FAILOVER_ENABLED
 *   PSP_CFG_BACKUP_HOST
 *   PSP_CFG_BACKUP_PORT
 *   PSP_CFG_TRANSPORT
 */
#error "pspCfg.h: PSP_OTHER profile is not configured."

#endif

/*==========================================================================
 * 4. SHARED NETWORK DEFAULTS
 *
 * These are application defaults, NOT certified PSP protocol limits.
 * Override them via the build system or a validated runtime/TMS config
 * when the PSP or deployment policy requires different values.
 *==========================================================================*/

#ifndef PSP_CFG_CONNECT_TIMEOUT_MS
#define PSP_CFG_CONNECT_TIMEOUT_MS 10000U /* Establish TCP/TLS connection. */
#endif

#ifndef PSP_CFG_SEND_TIMEOUT_MS
#define PSP_CFG_SEND_TIMEOUT_MS 10000U /* Complete request transmission. */
#endif

#ifndef PSP_CFG_RESPONSE_TIMEOUT_MS
#define PSP_CFG_RESPONSE_TIMEOUT_MS 30000U /* Await full host response. */
#endif

/* Never automatically resend a possibly delivered financial request:
 * its outcome may be unknown. Let txnMgr handle status inquiry/reversal
 * using PSP-approved transaction identifiers and procedures.
 */
#define PSP_CFG_AUTO_RETRY_FINANCIAL 0

/*==========================================================================
 * 5. PROTOCOL / BUSINESS RULES -- INTENTIONALLY NOT ASSUMED
 *
 * Define these in a separate PSP protocol profile when documentation is
 * available; do not fabricate default values:
 *
 *   - Message envelope and length prefix / TPDU / NII / header bytes
 *   - ISO 8583 variant, encoding, bitmap and field mappings
 *   - MAC algorithm/coverage and secure key references (never key values)
 *   - Sign-on, echo, key exchange, settlement and reversal rules
 *   - Purchase, refund, balance and other transaction capabilities
 *   - Terminal/merchant ID format and TMS parameter names
 *   - PSP response codes and receipt text mappings
 *
 * These rules belong in PSP-specific protocol/transaction modules, rather
 * than mixing ISO message logic with network connection configuration.
 *==========================================================================*/

/*==========================================================================
 * 6. COMPILE-TIME SANITY CHECKS
 *==========================================================================*/

#if (PSP_CFG_PRIMARY_PORT == 0U) || (PSP_CFG_PRIMARY_PORT > 65535U)
#error "pspCfg.h: PSP primary port must be in range 1..65535."
#endif

#if (PSP_CFG_TRANSPORT != PSP_TRANSPORT_TCP) &&                                \
    (PSP_CFG_TRANSPORT != PSP_TRANSPORT_TLS)
#error "pspCfg.h: Invalid PSP transport type."
#endif

#if (PSP_CFG_FAILOVER_ENABLED != 0) && (PSP_CFG_FAILOVER_ENABLED != 1)
#error "pspCfg.h: PSP_CFG_FAILOVER_ENABLED must be 0 or 1."
#endif

#if PSP_CFG_FAILOVER_ENABLED &&                                                \
    ((PSP_CFG_BACKUP_PORT == 0U) || (PSP_CFG_BACKUP_PORT > 65535U))
#error "pspCfg.h: Failover enabled but backup port is invalid."
#endif

#if (PSP_CFG_CONNECT_TIMEOUT_MS == 0U) || (PSP_CFG_SEND_TIMEOUT_MS == 0U) ||   \
    (PSP_CFG_RESPONSE_TIMEOUT_MS == 0U)
#error "pspCfg.h: All PSP timeout defaults must be positive."
#endif

/* Note: Preprocessor checks cannot validate an empty host string, DNS name,
 * TLS certificate trust or endpoint reachability. Check these at runtime.
 */

/*==========================================================================
 * 7. LEGACY COMPATIBILITY (OPTIONAL)
 *
 * Allows existing code using DEFAULT_SERVER_IP / DEFAULT_SERVER_PORT to
 * compile while call sites migrate to PSP_CFG_PRIMARY_HOST/PORT.
 * Remove once every call site has migrated.
 *==========================================================================*/

#ifndef DEFAULT_SERVER_IP
#define DEFAULT_SERVER_IP PSP_CFG_PRIMARY_HOST
#endif

#ifndef DEFAULT_SERVER_PORT
#define DEFAULT_SERVER_PORT STRINGIFY(PSP_CFG_PRIMARY_PORT)
#endif

#if PSP_SELECTED == PSP_PNA

/* Existing PNA configuration ... */

#define PSP_CFG_SUPPORT_RKI 1

#elif PSP_SELECTED == PSP_OTHER

/* Other PSP configuration ... */

#endif

#endif /* PSPCFG_H_ */
