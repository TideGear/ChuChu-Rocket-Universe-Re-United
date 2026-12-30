package com.reunited.ccr.builder;

import com.android.apksig.ApkSigner;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.security.KeyPair;
import java.security.KeyPairGenerator;
import java.security.KeyStore;
import java.security.PrivateKey;
import java.security.SecureRandom;
import java.security.Signature;
import java.security.cert.Certificate;
import java.security.cert.CertificateFactory;
import java.security.cert.X509Certificate;
import java.text.SimpleDateFormat;
import java.util.Collections;
import java.util.Date;
import java.util.Locale;
import java.util.TimeZone;

/**
 * Generates/persists a device-local 2048-bit RSA key + self-signed X.509v3 certificate
 * and signs the built 16 KB-aligned APK with v2 + v3 using Google's apksig library.
 */
final class ApkLocalSigner {
    private static final String KEYSTORE_NAME = "local_signing.p12";
    private static final String ALIAS = "reunited_local";
    private static final char[] PASSWORD = "reunited-local-device-key".toCharArray();

    // OID 1.2.840.113549.1.1.11 (sha256WithRSAEncryption)
    private static final byte[] OID_SHA256_RSA = new byte[] {
            0x2A, (byte) 0x86, 0x48, (byte) 0x86, (byte) 0xF7, 0x0D, 0x01, 0x01, 0x0B
    };
    // OID 2.5.4.3 (commonName)
    private static final byte[] OID_CN = new byte[] { 0x55, 0x04, 0x03 };

    static void signApk(File filesDir, File unsignedApk, File signedApk) throws Exception {
        KeyStore ks = loadOrCreateKeyStore(new File(filesDir, KEYSTORE_NAME));
        PrivateKey privateKey = (PrivateKey) ks.getKey(ALIAS, PASSWORD);
        X509Certificate cert = (X509Certificate) ks.getCertificate(ALIAS);

        File tmpOut = new File(signedApk.getParentFile(), signedApk.getName() + ".part");
        if (tmpOut.exists()) tmpOut.delete();

        ApkSigner.SignerConfig signerConfig = new ApkSigner.SignerConfig.Builder(
                ALIAS, privateKey, Collections.singletonList(cert)).build();

        ApkSigner signer = new ApkSigner.Builder(Collections.singletonList(signerConfig))
                .setInputApk(unsignedApk)
                .setOutputApk(tmpOut)
                .setV1SigningEnabled(false)
                .setV2SigningEnabled(true)
                .setV3SigningEnabled(true)
                .setAlignmentPreserved(true)
                .setMinSdkVersion(26)
                .build();
        signer.sign();

        if (signedApk.exists()) signedApk.delete();
        if (!tmpOut.renameTo(signedApk)) {
            throw new IllegalStateException("Failed to rename signed APK to " + signedApk);
        }
    }

    private static KeyStore loadOrCreateKeyStore(File ksFile) throws Exception {
        KeyStore ks = KeyStore.getInstance("PKCS12");
        if (ksFile.isFile()) {
            try (FileInputStream in = new FileInputStream(ksFile)) {
                ks.load(in, PASSWORD);
            }
            if (ks.containsAlias(ALIAS)) {
                return ks;
            }
        }
        KeyPairGenerator kpg = KeyPairGenerator.getInstance("RSA");
        kpg.initialize(2048, new SecureRandom());
        KeyPair kp = kpg.generateKeyPair();
        X509Certificate cert = createSelfSignedCert(kp, "ReUnited Local");

        ks.load(null, PASSWORD);
        ks.setKeyEntry(ALIAS, kp.getPrivate(), PASSWORD, new Certificate[] { cert });
        try (FileOutputStream out = new FileOutputStream(ksFile)) {
            ks.store(out, PASSWORD);
        }
        return ks;
    }

    private static X509Certificate createSelfSignedCert(KeyPair kp, String cn) throws Exception {
        byte[] sigAlg = derSeq(derObjId(OID_SHA256_RSA), new byte[] { 0x05, 0x00 });
        byte[] name = derSeq(derSet(derSeq(derObjId(OID_CN), derUtf8(cn))));

        long now = System.currentTimeMillis();
        Date notBefore = new Date(now - 86_400_000L);
        Date notAfter = new Date(now + 25L * 365L * 86_400_000L);
        byte[] validity = derSeq(derTime(notBefore), derTime(notAfter));

        byte[] serialBytes = new byte[8];
        new SecureRandom().nextBytes(serialBytes);
        serialBytes[0] &= 0x7F;
        if (serialBytes[0] == 0) serialBytes[0] = 1;
        byte[] serial = derInt(new BigInteger(1, serialBytes));

        byte[] version = derTag(0xA0, derInt(BigInteger.valueOf(2))); // v3
        byte[] spki = kp.getPublic().getEncoded();

        byte[] tbs = derSeq(version, serial, sigAlg, name, validity, name, spki);

        Signature sig = Signature.getInstance("SHA256withRSA");
        sig.initSign(kp.getPrivate());
        sig.update(tbs);
        byte[] sigBytes = sig.sign();

        byte[] certDer = derSeq(tbs, sigAlg, derBitString(sigBytes));
        CertificateFactory cf = CertificateFactory.getInstance("X.509");
        return (X509Certificate) cf.generateCertificate(new ByteArrayInputStream(certDer));
    }

    private static byte[] derTag(int tag, byte[] content) {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        out.write(tag);
        int len = content.length;
        if (len < 0x80) {
            out.write(len);
        } else if (len <= 0xFF) {
            out.write(0x81);
            out.write(len);
        } else if (len <= 0xFFFF) {
            out.write(0x82);
            out.write((len >> 8) & 0xFF);
            out.write(len & 0xFF);
        } else {
            out.write(0x83);
            out.write((len >> 16) & 0xFF);
            out.write((len >> 8) & 0xFF);
            out.write(len & 0xFF);
        }
        out.write(content, 0, content.length);
        return out.toByteArray();
    }

    private static byte[] concat(byte[]... parts) {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        for (byte[] p : parts) out.write(p, 0, p.length);
        return out.toByteArray();
    }

    private static byte[] derSeq(byte[]... parts) { return derTag(0x30, concat(parts)); }
    private static byte[] derSet(byte[]... parts) { return derTag(0x31, concat(parts)); }
    private static byte[] derObjId(byte[] oid) { return derTag(0x06, oid); }
    private static byte[] derUtf8(String s) { return derTag(0x0C, s.getBytes(StandardCharsets.UTF_8)); }
    private static byte[] derInt(BigInteger v) { return derTag(0x02, v.toByteArray()); }

    private static byte[] derBitString(byte[] data) {
        byte[] wrapped = new byte[data.length + 1];
        wrapped[0] = 0;
        System.arraycopy(data, 0, wrapped, 1, data.length);
        return derTag(0x03, wrapped);
    }

    private static byte[] derTime(Date date) {
        SimpleDateFormat fmt = new SimpleDateFormat("yyyyMMddHHmmss'Z'", Locale.US);
        fmt.setTimeZone(TimeZone.getTimeZone("UTC"));
        String full = fmt.format(date);
        int year = Integer.parseInt(full.substring(0, 4));
        if (year < 2050) {
            return derTag(0x17, full.substring(2).getBytes(StandardCharsets.US_ASCII));
        }
        return derTag(0x18, full.getBytes(StandardCharsets.US_ASCII));
    }
}
